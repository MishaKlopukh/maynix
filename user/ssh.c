/* Native, single-session SSH-2 client/server for MAYN32 and MAYN64. */
#ifdef SSH_HOST_TEST
#include "../tests/remote_host.h"
#else
#include "remote.h"
#endif
#include "ssh_transport.h"

static int ssh_contains_zero(const unsigned char *p, int n) {
    int i; for (i = 0; i < n; i++) if (!p[i]) return 1; return 0;
}
static int ssh_hex_digit(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}
static int ssh_unhex(const char *s, unsigned char *out, int n) {
    int i, a, b;
    if (strlen(s) != n * 2) return -1;
    for (i = 0; i < n; i++) {
        a = ssh_hex_digit(s[i * 2]); b = ssh_hex_digit(s[i * 2 + 1]);
        if (a < 0 || b < 0) return -1;
        out[i] = a * 16 + b;
    }
    return 0;
}
static int ssh_read_hex(const char *path, unsigned char *out, int n, int secret) {
    char buf[2306];
    int fd, got = 0, r;
#ifndef SSH_HOST_TEST
    mstat_t st;
    if (stat(path, &st) < 0 || st.type != FT_FILE || st.uid != 0 || (secret && (st.mode & 077))) return -1;
#else
    (void)secret;
#endif
    fd = open(path, 0);
    if (fd < 0 || n > 1152) { if (fd >= 0) close(fd); return -1; }
    while (got < n * 2 + 2) {
        r = read(fd, buf + got, n * 2 + 2 - got);
        if (r <= 0) break;
        got += r;
    }
    close(fd);
    if (got && buf[got - 1] == '\n') got--;
    if (got != n * 2) { ssh_wipe(buf, 2306); return -1; }
    buf[got] = 0; r = ssh_unhex(buf, out, n); ssh_wipe(buf, 2306); return r;
}
static int ssh_load_key(const char *path) {
    unsigned char key[1152];
    int r = ssh_read_hex(path, key, 1152, 1);
    if (!r) { memcpy(ss.host_n, key, 256); memcpy(ss.host_d, key + 256, 256); memcpy(ss.host_crt, key + 512, 640); }
    ssh_wipe(key, 1152); return r;
}
static int ssh_simple(int msg) {
    ssh_buf_t b; sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, msg); return ssh_send(&b);
}
static int ssh_channel(int msg, unsigned int peer) {
    ssh_buf_t b; sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, msg); sb_u32(&b, peer); return ssh_send(&b);
}
static int ssh_adjust(unsigned int peer, unsigned int n) {
    ssh_buf_t b; sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 93); sb_u32(&b, peer); sb_u32(&b, n); return ssh_send(&b);
}
static int ssh_data(unsigned int peer, const char *p, int n) {
    ssh_buf_t b; sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 94); sb_u32(&b, peer); sb_string(&b, (const unsigned char *)p, n); return ssh_send(&b);
}
static int ssh_global(ssh_buf_t *b) {
    int n, want;
    sg_string(b, &n); want = sg_byte(b);
    if (b->bad) return -1;
    return want ? ssh_simple(82) : 0;
}

#ifdef CMD_SSHD
static unsigned char password_record[64], authorized_pin[32];
static int have_password, have_authorized;
static int ssh_server_auth(void) {
    ssh_buf_t b, signbuf, sigbuf;
    int msg, tries = 0, packets = 0, user_ok, n, len, have_sig, signed_n, ok;
    unsigned char *p, *key, *sigp, sig[256], digest[32];
    ssh_set_stage("authentication");
    if (ssh_next(&b) != 5 || !sg_text(&b, "ssh-userauth") || b.at != b.n) return -1;
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 6); sb_text(&b, "ssh-userauth");
    if (ssh_send(&b) < 0) return -1;
    while (tries < 3 && packets++ < 16) {
        msg = ssh_next(&b);
        if (msg != 50) return -1;
        user_ok = sg_text(&b, "root");
        if (!sg_text(&b, "ssh-connection")) return -1;
        ok = 0;
        /* Keep a separate view while trying method names. */
        sigbuf = b;
        if (sg_text(&b, "password")) {
            if (sg_byte(&b)) return -1; /* password change unsupported */
            p = sg_string(&b, &n);
            if (b.bad || b.at != b.n || n < 1 || n > 128) return -1;
            if (have_password) {
                ssh_pbkdf(p, n, password_record, digest);
                ok = user_ok && crypto_ct_memeq(digest, password_record + 32, 32);
            }
            ssh_wipe(p, n); ssh_wipe(digest, 32); tries++;
        } else {
            b = sigbuf;
            if (sg_text(&b, "publickey")) {
                have_sig = sg_byte(&b);
                if (!sg_text(&b, "rsa-sha2-256")) goto auth_fail;
                key = sg_string(&b, &len);
                if (b.bad || len > 280) return -1;
                crypto_sha256(key, len, digest);
                if (!have_authorized || !user_ok || !crypto_ct_memeq(digest, authorized_pin, 32) || ssh_parse_host(key, len) < 0) goto auth_fail;
                if (!have_sig) {
                    if (b.at != b.n) return -1;
                    sb_init(&signbuf, ssh_message, SSH_OUT); sb_byte(&signbuf, 60);
                    sb_text(&signbuf, "rsa-sha2-256"); sb_string(&signbuf, key, len);
                    if (ssh_send(&signbuf) < 0) return -1;
                    continue;
                }
                signed_n = b.at;
                p = sg_string(&b, &n);
                if (b.bad || b.at != b.n) return -1;
                sb_init(&sigbuf, p, n); sigbuf.n = n;
                if (!sg_text(&sigbuf, "rsa-sha2-256")) return -1;
                sigp = sg_string(&sigbuf, &n);
                if (sigbuf.bad || sigbuf.at != sigbuf.n || n < 1 || n > 256) return -1;
                memset(sig, 0, 256); memcpy(sig + 256 - n, sigp, n);
                sb_init(&signbuf, ssh_message, SSH_OUT);
                sb_string(&signbuf, ss.hash, 32); sb_raw(&signbuf, b.p, signed_n);
                ok = !signbuf.bad && ssh_signature(sig, signbuf.p, signbuf.n, 0) == 0;
                tries++;
            } else {
                b = sigbuf;
                if (!sg_text(&b, "none") || b.bad || b.at != b.n) tries++;
            }
        }
        if (ok) return ssh_simple(52);
    auth_fail:
        sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 51);
        sb_text(&b, have_password && have_authorized ? "publickey,password" : have_password ? "password" : "publickey");
        sb_byte(&b, 0);
        if (ssh_send(&b) < 0) return -1;
    }
    return -1;
}
static int ssh_server_session(void) {
    ssh_buf_t b, out;
    unsigned int peer = 0, window = 0, maximum = 0, credit = 1024, add, channel;
    int open_channel = 0, master = -1, pid = -1, status = 0, exited = 0;
    int n, msg, want, ok, cols = 80, rows = 24, pending_n = 0, eof = 0, rc = -1;
    char io[512], pending[1024], command[192];
    unsigned char *p;
    ssh_set_stage("session");
    while (1) {
        if (master >= 0 && pending_n > 0) {
            n = write(master, pending, pending_n);
            if (n < 0) break;
            if (n > 0) {
                memmove(pending, pending + n, pending_n - n); pending_n -= n; credit += n;
                if (ssh_adjust(peer, n) < 0) break;
            }
        }
        if (master >= 0 && eof == 1 && !pending_n) { pty_eof(master); eof = 2; }
        if (pid > 0 && !exited && waitpid(pid, &status, WNOHANG) > 0) exited = 1;
        if (master >= 0 && window > 0) {
            n = pty_avail(master);
            if (n > 0) {
                if (n > 512) n = 512;
                if ((unsigned int)n > window) n = window;
                if ((unsigned int)n > maximum) n = maximum;
                n = read(master, io, n);
                if (n > 0) { if (ssh_data(peer, io, n) < 0) break; window -= n; }
            }
        }
        if (exited && pty_avail(master) <= 0) {
            sb_init(&out, ssh_message, SSH_OUT); sb_byte(&out, 98); sb_u32(&out, peer);
            sb_text(&out, "exit-status"); sb_byte(&out, 0); sb_u32(&out, (status & 127) ? 128 + (status & 127) : (status >> 8) & 255);
            if (ssh_send(&out) < 0 || ssh_channel(96, peer) < 0 || ssh_channel(97, peer) < 0) break;
            rc = 0; break;
        }
        n = ssh_recv(&b);
        if (n < 0) break;
        if (n == 0) { sched_yield(); continue; }
        msg = sg_byte(&b);
        if (msg == 2 || msg == 4) continue;
        if (msg == 80) { if (ssh_global(&b) < 0) break; continue; }
        if (msg == 90) {
            if (open_channel || !sg_text(&b, "session")) break;
            peer = sg_u32(&b); window = sg_u32(&b); maximum = sg_u32(&b);
            if (b.bad || b.at != b.n || !maximum) break;
            if (maximum > 32768) maximum = 32768;
            sb_init(&out, ssh_message, SSH_OUT); sb_byte(&out, 91); sb_u32(&out, peer);
            sb_u32(&out, 0); sb_u32(&out, 1024); sb_u32(&out, 1024);
            if (ssh_send(&out) < 0) break;
            open_channel = 1; continue;
        }
        if (!open_channel) break;
        channel = sg_u32(&b);
        if (b.bad || channel != 0) break;
        if (msg == 93) {
            add = sg_u32(&b);
            if (b.bad || b.at != b.n || add > 0xFFFFFFFFu - window) break;
            window += add;
        } else if (msg == 94) {
            p = sg_string(&b, &n);
            if (b.bad || b.at != b.n || master < 0 || eof || n > 1024 || (unsigned int)n > credit || n > 1024 - pending_n) break;
            memcpy(pending + pending_n, p, n); pending_n += n; credit -= n;
        } else if (msg == 96) {
            if (b.at != b.n) break;
            eof = 1;
        } else if (msg == 97) {
            ssh_channel(97, peer); rc = 0; break;
        } else if (msg == 98) {
            ssh_buf_t request = b;
            ok = 0;
            if (sg_text(&b, "pty-req")) {
                want = sg_byte(&b); sg_string(&b, &n);
                cols = sg_u32(&b); rows = sg_u32(&b); sg_u32(&b); sg_u32(&b); sg_string(&b, &n);
                ok = !b.bad && b.at == b.n && pid < 0 && cols > 0 && cols <= 65535 && rows > 0 && rows <= 65535;
            } else {
                b = request;
                if (sg_text(&b, "window-change")) {
                    want = sg_byte(&b); cols = sg_u32(&b); rows = sg_u32(&b); sg_u32(&b); sg_u32(&b);
                    ok = !b.bad && b.at == b.n && cols > 0 && cols <= 65535 && rows > 0 && rows <= 65535;
                    if (ok && master >= 0) pty_set_size(master, cols, rows);
                } else {
                    b = request;
                    if (sg_text(&b, "shell")) {
                        want = sg_byte(&b);
                        if (!b.bad && b.at == b.n && pid < 0) {
                            pid = remote_shell(&master, (const char *)0); ok = pid > 0;
                        }
                    } else {
                        b = request;
                        if (sg_text(&b, "exec")) {
                            want = sg_byte(&b); p = sg_string(&b, &n);
                            if (!b.bad && b.at == b.n && n > 0 && n < 192 && pid < 0 && !ssh_contains_zero(p, n)) {
                                memcpy(command, p, n); command[n] = 0;
                                pid = remote_shell(&master, command); ok = pid > 0;
                            }
                        } else {
                            b = request; sg_string(&b, &n); want = sg_byte(&b);
                        }
                    }
                    if (ok && master >= 0) pty_set_size(master, cols, rows);
                }
            }
            if (b.bad) break;
            if (want && ssh_channel(ok ? 99 : 100, peer) < 0) break;
        } else if (msg != 99 && msg != 100) break;
    }
    remote_stop(master, exited ? -1 : pid);
    return rc;
}
int main(void) {
    int listener, fd, i, port = 22, once = 0, rc = 0;
    const char *key = "/etc/ssh.key", *auth = "/etc/ssh.auth", *pass = "/etc/ssh.pass";
    for (i = 1; i < u_argc(); i++) {
        const char *a = u_argv(i);
        if (!strcmp(a, "-p") && i + 1 < u_argc()) port = remote_port(u_argv(++i));
        else if (!strcmp(a, "-h") && i + 1 < u_argc()) key = u_argv(++i);
        else if (!strcmp(a, "-a") && i + 1 < u_argc()) auth = u_argv(++i);
        else if (!strcmp(a, "-P") && i + 1 < u_argc()) pass = u_argv(++i);
        else if (!strcmp(a, "-1")) once = 1;
        else if (!strcmp(a, "-v")) ssh_verbose = 1;
        else { port = -1; break; }
    }
    if (port < 0) { u_puts("usage: sshd [-1] [-p port] [-h key] [-a authorized-pin] [-P password-record]\n"); return 1; }
    have_password = ssh_read_hex(pass, password_record, 64, 1) == 0;
    have_authorized = ssh_read_hex(auth, authorized_pin, 32, 1) == 0;
    if ((!have_password && !have_authorized) || ssh_load_key(key) < 0) {
        u_puts("sshd: provision a host key and credentials (root-owned mode 0600) first\n"); return 1;
    }
    if (ssh_random(ss.pin, 32) < 0) { u_puts("sshd: no healthy cryptographic RNG\n"); ssh_wipe(&ss, sizeof(ss)); return 1; }
    listener = m_socket(SOCK_STREAM);
    if (listener < 0) return 1;
    m_sock_cloexec(listener);
    if (m_bind(listener, port) < 0 || m_listen(listener) < 0) { close(listener); u_puts("sshd: listen failed\n"); return 1; }
    u_printf("sshd: listening on %d\n", port);
    do {
        fd = -1;
        while (fd < 0) {
            fd = m_accept(listener, (int *)0, (int *)0);
            if (fd < 0) sched_yield();
        }
        memset(&ss, 0, sizeof(ss)); ss.fd = fd; ss.server = 1;
        m_sock_cloexec(fd);
        crypto_hw_acquire();
        int session_ok = ssh_load_key(key) == 0 && ssh_handshake() == 0;
        ssh_wipe(ss.host_d, 256); ssh_wipe(ss.host_crt, 640);
        if (!session_ok || ssh_server_auth() < 0 || ssh_server_session() < 0) {
            u_printf("sshd: session ended during %s\n", ssh_stage); rc = 1;
        }
        crypto_hw_release(); close(fd); ssh_wipe(&ss, sizeof(ss));
    } while (!once);
    close(listener); ssh_wipe(password_record, 64); return rc;
}
#else
static int ssh_client_closed;
static int ssh_password(char *out) {
    int n = 0; char c;
    if (!isatty(0)) { u_puts("ssh: use -i identity for redirected input\n"); return -1; }
    u_puts("Password: "); tty_ctl(1, 1);
    while (read(0, &c, 1) == 1) {
        if (c == 13 || c == 10) break;
        if (c == 3 || c == 4) { n = -1; break; }
        if ((c == 8 || c == 127) && n > 0) n--;
        else if ((c & 255) >= 32 && n < 128) out[n++] = c;
    }
    tty_ctl(1, 0); u_puts("\n"); return n;
}
static int ssh_client_auth(const char *user, const char *identity) {
    ssh_buf_t b, sigbuf, signedbuf;
    unsigned char sig[256], blob[280], signed_msg[1024];
    char password[128]; int n;
    ssh_set_stage("authentication");
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 5); sb_text(&b, "ssh-userauth");
    if (ssh_send(&b) < 0 || ssh_next(&b) != 6 || !sg_text(&b, "ssh-userauth") || b.at != b.n) return -1;
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 50); sb_text(&b, user); sb_text(&b, "ssh-connection");
    if (identity) {
        if (ssh_load_key(identity) < 0) return -1;
        ssh_host_blob(); sb_text(&b, "publickey"); sb_byte(&b, 1); sb_text(&b, "rsa-sha2-256"); sb_string(&b, ss.host_blob, ss.host_blob_n);
        sb_init(&signedbuf, signed_msg, 1024); sb_string(&signedbuf, ss.hash, 32); sb_raw(&signedbuf, b.p, b.n);
        if (signedbuf.bad || ssh_signature(sig, signedbuf.p, signedbuf.n, 1) < 0) return -1;
        ssh_wipe(ss.host_d, 256); ssh_wipe(ss.host_crt, 640);
        sb_init(&sigbuf, blob, 280); sb_text(&sigbuf, "rsa-sha2-256"); sb_string(&sigbuf, sig, 256);
        sb_string(&b, blob, sigbuf.n); ssh_wipe(sig, 256);
    } else {
        n = ssh_password(password); if (n < 0) return -1;
        sb_text(&b, "password"); sb_byte(&b, 0); sb_string(&b, (unsigned char *)password, n); ssh_wipe(password, 128);
    }
    n = ssh_send(&b); ssh_wipe(ssh_message, SSH_OUT);
    if (n < 0) return -1;
    do { n = ssh_next(&b); } while (n == 53); /* banner */
    return n == 52 && b.at == b.n ? 0 : -1;
}
static int ssh_client_reply(ssh_buf_t *b, unsigned int *window) {
    int msg;
    while (1) {
        msg = ssh_next(b);
        if (msg == 80) { if (ssh_global(b) < 0) return -1; continue; }
        if (msg == 93) {
            unsigned int channel = sg_u32(b), add = sg_u32(b);
            if (b->bad || b->at != b->n || channel != 0 || add > 0xFFFFFFFFu - *window) return -1;
            *window += add; continue;
        }
        return msg;
    }
}
static int ssh_client_request(unsigned int peer, unsigned int *window, const char *name, const char *arg) {
    ssh_buf_t b;
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 98); sb_u32(&b, peer); sb_text(&b, name); sb_byte(&b, 1);
    if (arg) sb_text(&b, arg);
    if (ssh_send(&b) < 0 || ssh_client_reply(&b, window) != 99 || sg_u32(&b) != 0 || b.bad || b.at != b.n) return -1;
    return 0;
}
static int ssh_client_session(const char *command) {
    ssh_buf_t b; unsigned char *p;
    unsigned int peer, window = 0, maximum, add, credit = 32768;
    int msg, n, raw = 0, eof = 0, rc = 255, want, exit_seen = 0, escape = 0;
    char io[256];
    ssh_set_stage("channel open");
    sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 90); sb_text(&b, "session");
    sb_u32(&b, 0); sb_u32(&b, 32768); sb_u32(&b, 32768);
    if (ssh_send(&b) < 0 || ssh_client_reply(&b, &window) != 91 || sg_u32(&b) != 0) return 255;
    peer = sg_u32(&b); window = sg_u32(&b); maximum = sg_u32(&b);
    if (b.bad || b.at != b.n || !maximum) return 255;
    if (maximum > 32768) maximum = 32768;
    if (!command && isatty(0)) {
        int size = tty_ctl(2, 0);
        if (size <= 0) size = (24 << 16) | 80;
        sb_init(&b, ssh_message, SSH_OUT); sb_byte(&b, 98); sb_u32(&b, peer); sb_text(&b, "pty-req"); sb_byte(&b, 1);
        sb_text(&b, "vt100"); sb_u32(&b, size & 65535); sb_u32(&b, (size >> 16) & 65535); sb_u32(&b, 0); sb_u32(&b, 0); sb_text(&b, "");
        if (ssh_send(&b) < 0 || ssh_client_reply(&b, &window) != 99 || sg_u32(&b) != 0 || b.bad || b.at != b.n) return 255;
    }
    ssh_set_stage("session request");
    if (ssh_client_request(peer, &window, command ? "exec" : "shell", command) < 0) return 255;
    if (isatty(0)) { tty_ctl(1, 1); raw = 1; }
    ssh_set_stage("session");
    while (1) {
        n = ssh_recv(&b);
        if (n < 0) break;
        if (n > 0) {
            msg = sg_byte(&b);
            if (msg == 2 || msg == 4) continue;
            if (msg == 80) { if (ssh_global(&b) < 0) break; continue; }
            if (sg_u32(&b) != 0 || b.bad) break;
            if (msg == 93) {
                add = sg_u32(&b); if (b.bad || b.at != b.n || add > 0xFFFFFFFFu - window) break;
                window += add;
            } else if (msg == 94 || msg == 95) {
                int dest = 1;
                if (msg == 95 && sg_u32(&b) != 1) break;
                if (msg == 95) dest = 2;
                p = sg_string(&b, &n);
                if (b.bad || b.at != b.n || (unsigned int)n > credit) break;
                if (remote_write(dest, (char *)p, n) < 0 || ssh_adjust(peer, n) < 0) break;
            } else if (msg == 96) {
                if (b.at != b.n) break;
            } else if (msg == 97) {
                ssh_channel(97, peer); ssh_client_closed = 1;
                if (!exit_seen) rc = 255;
                break;
            } else if (msg == 98) {
                ssh_buf_t req = b;
                if (sg_text(&b, "exit-status")) {
                    want = sg_byte(&b); rc = sg_u32(&b) & 255; exit_seen = 1;
                    if (b.bad || b.at != b.n) { rc = 255; break; }
                    if (want && ssh_channel(99, peer) < 0) break;
                } else {
                    b = req; sg_string(&b, &n); want = sg_byte(&b);
                    if (b.bad || (want && ssh_channel(100, peer) < 0)) break;
                }
            } else if (msg != 99 && msg != 100) break;
        }
        if (!eof && window && (!raw || (tty_ctl(0, 0) & 1))) {
            n = raw ? 1 : 256; if ((unsigned int)n > window) n = window;
            if ((unsigned int)n > maximum) n = maximum;
            n = read(0, io, n);
            if (n <= 0) { eof = 1; if (ssh_channel(96, peer) < 0) break; }
            else {
                if (raw && (io[0] & 255) == 29) { escape = 1; break; }
                if (ssh_data(peer, io, n) < 0) break;
                window -= n;
            }
        }
        sched_yield();
    }
    if (raw) tty_ctl(1, 0);
    if (escape) ssh_client_closed = 1;
    return escape ? 0 : ssh_client_closed ? rc : 255;
}
int main(void) {
    const char *host = (const char *)0, *fingerprint = (const char *)0;
    const char *identity = (const char *)0, *user = "root", *command = (const char *)0;
    int i, ip, fd, port = 22, rc = 255;
    for (i = 1; i < u_argc(); i++) {
        const char *a = u_argv(i);
        if (!strcmp(a, "-p") && i + 1 < u_argc()) port = remote_port(u_argv(++i));
        else if (!strcmp(a, "-F") && i + 1 < u_argc()) fingerprint = u_argv(++i);
        else if (!strcmp(a, "-i") && i + 1 < u_argc()) identity = u_argv(++i);
        else if (!strcmp(a, "-l") && i + 1 < u_argc()) user = u_argv(++i);
        else if (!strcmp(a, "-v")) ssh_verbose = 1;
        else if (a[0] == '-') { port = -1; break; }
        else if (!host) host = a;
        else if (!command) command = a;
        else { port = -1; break; }
    }
    if (!host || !fingerprint || port < 0 || strlen(user) > 64 || ssh_unhex(fingerprint, ss.pin, 32) < 0) {
        u_puts("usage: ssh -F host-SHA256-hex [-i identity] [-l user] [-p port] host ['command']\n"); return 1;
    }
    if (ssh_random(ss.private_key, 32) < 0) { u_puts("ssh: no healthy cryptographic RNG\n"); return 1; }
    if (net_resolve(host, &ip) < 0) { u_puts("ssh: cannot resolve host\n"); return 1; }
    fd = m_socket(SOCK_STREAM);
    if (fd < 0) return 1;
    if (m_connect(fd, ip, port) < 0) { close(fd); u_puts("ssh: connect failed\n"); return 1; }
    ss.fd = fd; crypto_hw_acquire();
    if (ssh_handshake() == 0 && ssh_client_auth(user, identity) == 0) rc = ssh_client_session(command);
    if (rc == 255 && !ssh_client_closed) dprintf(2, "ssh: failed during %s\n", ssh_stage);
    crypto_hw_release(); close(fd); ssh_wipe(&ss, sizeof(ss)); ssh_wipe(ssh_message, SSH_OUT);
    return rc;
}
#endif
