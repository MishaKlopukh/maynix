#ifdef __MCC__
#include <mexe_sys.h>
#endif
char b[64];
int main(){int fd=open("/tmp/big.dat",13);int i,j,n=0,s=0;
for(i=0;i<32;i++){for(j=0;j<64;j++){b[j]=65+((i+j)&15);}write(fd,b,64);}
close(fd);fd=open("/tmp/big.dat",0);
while((j=read(fd,b,64))>0){n+=j;for(i=0;i<j;i++){s+=b[i];}}
close(fd);putint(n);putc(32);putint(s);putc(10);return n;}