/* Host-side MFS3 image inspector and extractor. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>

#define BLOCK_WORDS 256u
#define MAX_INODES 512u
#define DIRECT 5u
#define MFS_MAGIC 0x4d465333u
#define MXBT_MAGIC 0x4d584254u

static uint32_t *words;
static size_t word_count;
static unsigned word_bytes;
static uint32_t base, blocks, ino_lba, data_lba, ninos;
static char paths[MAX_INODES][2048];

static int32_t s32(uint32_t v) { return (int32_t)v; }
static uint32_t at(uint64_t i) { return i < word_count ? words[i] : 0; }
static int valid_block(int b) { return b >= 0 && (uint32_t)b < blocks; }

static int read_image(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return -1; }
    if (fseek(f, 0, SEEK_END) || ftell(f) < 0) { perror(path); fclose(f); return -1; }
    long len = ftell(f);
    rewind(f);
    if (len % 4) { fprintf(stderr, "mfs3: image length is not word aligned\n"); fclose(f); return -1; }
    unsigned char *raw = malloc((size_t)len ? (size_t)len : 1);
    if (!raw || fread(raw, 1, (size_t)len, f) != (size_t)len) { perror("read image"); free(raw); fclose(f); return -1; }
    fclose(f);
    uint32_t magic4 = ((uint32_t)raw[0]<<24)|((uint32_t)raw[1]<<16)|((uint32_t)raw[2]<<8)|raw[3];
    if (magic4 == MXBT_MAGIC || magic4 == MFS_MAGIC) word_bytes = 4;
    else if ((size_t)len >= 8 && ((((uint32_t)raw[0]<<24)|((uint32_t)raw[1]<<16)|((uint32_t)raw[2]<<8)|raw[3]) == 0)) word_bytes = 8;
    else { fprintf(stderr, "mfs3: cannot identify 32-bit or 64-bit big-endian word image\n"); free(raw); return -1; }
    word_count = (size_t)len / word_bytes;
    words = calloc(word_count ? word_count : 1, sizeof(*words));
    if (!words) { perror("calloc"); free(raw); return -1; }
    for (size_t i=0; i<word_count; i++) {
        size_t p=i*word_bytes+(word_bytes==8?4:0);
        words[i]=((uint32_t)raw[p]<<24)|((uint32_t)raw[p+1]<<16)|((uint32_t)raw[p+2]<<8)|raw[p+3];
    }
    free(raw);
    if (at(0) == MXBT_MAGIC) base=at(9);
    else if (at(0) == MFS_MAGIC) base=0;
    else { fprintf(stderr,"mfs3: no MXBT or MFS3 signature\n"); return -1; }
    if ((uint64_t)base+10 >= word_count || at((uint64_t)base*BLOCK_WORDS) != MFS_MAGIC) {
        fprintf(stderr,"mfs3: MFS3 superblock not found at LBA %u\n",base); return -1;
    }
    uint64_t sb=(uint64_t)base*BLOCK_WORDS;
    blocks=at(sb+1); ino_lba=at(sb+3); data_lba=at(sb+4); ninos=at(sb+5);
    if (!blocks || blocks > 16777216u || !ninos || ninos > MAX_INODES || data_lba>=blocks ||
        (uint64_t)(base+blocks)*BLOCK_WORDS > word_count || ino_lba>=blocks ||
        (uint64_t)base+ino_lba+ninos*16u/ BLOCK_WORDS > base+blocks) {
        fprintf(stderr,"mfs3: invalid or truncated MFS3 geometry\n"); return -1;
    }
    return 0;
}

static uint32_t fsword(uint32_t blk, uint32_t off) { return at(((uint64_t)base+blk)*BLOCK_WORDS+off); }
static int inode_word(uint32_t ino, uint32_t off) {
    return s32(at(((uint64_t)base+ino_lba)*BLOCK_WORDS+(uint64_t)ino*16+off));
}
static void inode_name(uint32_t ino, char *out) {
    for (unsigned i=0;i<4;i++) {
        uint32_t v=(uint32_t)inode_word(ino,12+i);
        out[i*4]=(char)(v>>24); out[i*4+1]=(char)(v>>16); out[i*4+2]=(char)(v>>8); out[i*4+3]=(char)v;
    }
    out[15]=0;
}
static int block_for(uint32_t ino, uint32_t idx) {
    if (idx<DIRECT) return inode_word(ino,4+idx);
    idx-=DIRECT;
    if (idx<256) { int b=inode_word(ino,9); return valid_block(b)?s32(fsword((uint32_t)b,idx)):-1; }
    idx-=256;
    if (idx>=65536) return -1;
    int b=inode_word(ino,10);
    if (!valid_block(b)) return -1;
    int sub=s32(fsword((uint32_t)b,idx/256));
    return valid_block(sub)?s32(fsword((uint32_t)sub,idx%256)):-1;
}
static void build_paths(void) {
    strcpy(paths[0], "/");
    for (unsigned pass=0;pass<ninos;pass++) for (uint32_t i=1;i<ninos;i++) {
        if (!inode_word(i,0) || paths[i][0]) continue;
        int p=inode_word(i,2); if (p<0 || (uint32_t)p>=ninos || !paths[p][0]) continue;
        char name[16]; inode_name(i,name);
        if (!name[0] || strchr(name,'/') || !strcmp(name,".") || !strcmp(name,"..")) continue;
        snprintf(paths[i],sizeof(paths[i]),"%s%s%s",paths[p],strcmp(paths[p],"/")?"/":"",name);
    }
}
static void list(void) {
    unsigned used=0;
    for(uint32_t i=0;i<ninos;i++) if(inode_word(i,0)) {
        used++; char *type="?"; int t=inode_word(i,1);
        if(t==1) type="file"; else if(t==2) type="dir"; else if(t==3) type="dev"; else if(t==4) type="bin"; else if(t==5) type="link"; else if(t==6) type="fifo";
        printf("%4u %-4s %10d  %s\n",i,type,inode_word(i,3),paths[i][0]?paths[i]:"<orphan>");
    }
    printf("MFS3 at LBA %u: %u blocks, %u/%u inodes, %u-bit image words\n",base,blocks,used,ninos,word_bytes*8);
}
static int find_path(const char *path) {
    while (*path=='/') path++;
    size_t len=strlen(path);
    while (len && path[len-1]=='/') len--;
    if (!len) return 0;
    for (uint32_t i=1;i<ninos;i++) if (paths[i][0] && strlen(paths[i])==len+1 &&
        paths[i][0]=='/' && !memcmp(paths[i]+1,path,len)) return (int)i;
    return -1;
}
static const char *type_name(int t) {
    if(t==1)return "file"; if(t==2)return "dir"; if(t==3)return "dev";
    if(t==4)return "bin"; if(t==5)return "link"; if(t==6)return "fifo";
    return "?";
}
static int ls(const char *path) {
    int dir=find_path(path);
    if(dir<0 || inode_word((uint32_t)dir,1)!=2) { fprintf(stderr,"mfs3: not a directory: %s\n",path); return 1; }
    int found=0;
    for(uint32_t i=0;i<ninos;i++) if(inode_word(i,0) && i!=(uint32_t)dir && inode_word(i,2)==dir) {
        char name[16]; inode_name(i,name);
        printf("%-4s %10d  %s\n",type_name(inode_word(i,1)),inode_word(i,3),name);
        found=1;
    }
    if(!found) puts("(empty)");
    return 0;
}
static int cat(const char *path) {
    int ino=find_path(path);
    if(ino<0) { fprintf(stderr,"mfs3: no such path: %s\n",path); return 1; }
    int type=inode_word((uint32_t)ino,1), size=inode_word((uint32_t)ino,3);
    if(type!=1 && type!=4 && type!=5 && type!=6) { fprintf(stderr,"mfs3: not a file: %s\n",path); return 1; }
    if(size<0) { fprintf(stderr,"mfs3: invalid file size: %s\n",path); return 1; }
    int bytes=(inode_word((uint32_t)ino,11)&(1u<<29))!=0;
    for(int i=0;i<size;i++) {
        int b=block_for((uint32_t)ino,(uint32_t)(i>>8));
        uint32_t v=valid_block(b)?fsword((uint32_t)b,(uint32_t)i&255):0;
        if(bytes) { if(putchar((unsigned char)v)==EOF) return 1; }
        else for(unsigned k=word_bytes;k>0;k--) if(putchar((unsigned char)(v>>((k-1)*8)))==EOF) return 1;
    }
    return fflush(stdout)?1:0;
}
static int mkdirs(const char *path) {
    char tmp[4096]; size_t n=strlen(path); if(n>=sizeof(tmp)) return -1;
    memcpy(tmp,path,n+1);
    for(char *p=tmp+1;*p;p++) if(*p=='/') { *p=0; if(mkdir(tmp,0755)&&errno!=EEXIST)return -1; *p='/'; }
    return mkdir(tmp,0755)&&errno!=EEXIST?-1:0;
}
static int extract_one(uint32_t ino,const char *dest) {
    int type=inode_word(ino,1), size=inode_word(ino,3), meta=inode_word(ino,11);
    if(type==2) return mkdirs(dest);
    if(type!=1 && type!=4 && type!=5 && type!=6) return 0;
    if(size<0) return -1;
    char parent[4096]; if(strlen(dest)>=sizeof(parent))return -1; strcpy(parent,dest);
    char *slash=strrchr(parent,'/'); if(slash){if(slash==parent)slash[1]=0;else *slash=0; if(mkdirs(parent))return -1;}
    FILE *f=fopen(dest,"wb"); if(!f){perror(dest);return -1;}
    int bytes=(meta&(1u<<29))!=0;
    for(int i=0;i<size;i++) {
        int b=block_for(ino,(uint32_t)(i>>8));
        uint32_t v=valid_block(b)?fsword((uint32_t)b,(uint32_t)i&255):0;
        if(bytes) { unsigned char c=(unsigned char)v; if(fwrite(&c,1,1,f)!=1)goto fail; }
        else { unsigned char out[8]; for(unsigned k=0;k<word_bytes;k++) out[word_bytes-1-k]=(unsigned char)(v>>(k*8)); if(fwrite(out,1,word_bytes,f)!=word_bytes)goto fail; }
    }
    if(fclose(f)) return -1; return 0;
fail: perror(dest); fclose(f); return -1;
}
static int extract_all(const char *dir) {
    for(uint32_t i=0;i<ninos;i++) if(inode_word(i,0) && paths[i][0]) {
        char out[4096]; int n=snprintf(out,sizeof(out),"%s%s",dir,paths[i]);
        if(n<0 || (size_t)n>=sizeof(out) || extract_one(i,out)) return -1;
    }
    return 0;
}
int main(int argc,char **argv) {
    if(argc<3 || (strcmp(argv[1],"list")&&strcmp(argv[1],"ls")&&strcmp(argv[1],"cat")&&strcmp(argv[1],"extract"))) {
        fprintf(stderr,"Usage: %s list IMAGE | ls IMAGE [PATH] | cat IMAGE PATH | extract IMAGE [DIRECTORY]\n",argv[0]); return 2;
    }
    if(read_image(argv[2])) return 1;
    build_paths();
    int rc=0;
    if(!strcmp(argv[1],"list")) list();
    else if(!strcmp(argv[1],"ls")) rc=ls(argc>3?argv[3]:"/");
    else if(!strcmp(argv[1],"cat")) { if(argc<4){fprintf(stderr,"Usage: %s cat IMAGE PATH\n",argv[0]);return 2;} rc=cat(argv[3]); }
    else { const char *dir=argc>3?argv[3]:"mfs3-root"; if(mkdirs(dir)||extract_all(dir)){fprintf(stderr,"mfs3: extraction failed\n");rc=1;} else printf("Extracted MFS3 tree to %s\n",dir); }
    free(words); return rc;
}
