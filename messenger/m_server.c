/* m_server.c
 * 실습 5-10 (팀과제) i, ii, iv : 채팅방 + 사용자 등록 + 파일 전송을 지원하는 메신저 서버
 *   - 5-6 의 select 채팅 서버를 확장했다. (한 프로세스가 select 로 모든 클라이언트를 처리)
 *   - 통신 규약(프로토콜): 텍스트 "한 줄 명령"  + (파일 전송일 때만) 이어지는 "원시 바이트"
 *
 *  [클라이언트 -> 서버]                             [서버 -> 클라이언트]
 *   REGISTER <id> <pw>   사용자 등록                 OK <메시지>        성공
 *   LOGIN <id> <pw>      로그인                      ERR <메시지>       실패
 *   JOIN <방이름>         방 입장(없으면 생성)         SYS <메시지>       시스템 알림
 *   LEAVE                방에서 나감(로비로)           CHAT <방> <보낸이> <내용>
 *   ROOMS / USERS / FILES  목록 조회                 FILE <보낸이> <파일명> <크기>   새 파일 알림
 *   MSG <내용>            현재 방에 채팅              DATA <파일명> <크기>\n<크기만큼의 바이트>
 *   SEND <파일명> <크기>\n<바이트>   방에 파일 올리기
 *   GET <파일명>          방의 파일 내려받기
 *   QUIT
 *
 *  파일 전송 방식: "서버 중계(저장) 방식"  클라이언트 -> 서버(uploads/방이름/) -> 요청한 클라이언트
 *  (FTP 처럼 '명령 + 데이터' 를 구분하되, 연결을 하나만 쓰는 단순한 형태)
 *
 * 사용법: ./m_server [포트=9200]
 * 컴파일: gcc -Wall -O2 -o m_server m_server.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <signal.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>

#define MAX_CLIENTS 64
#define BUFSZ       8192
#define MAX_FILE    (20L * 1024 * 1024)      /* 업로드 최대 20MB */
#define USERS_FILE  "users.txt"

typedef struct {
    int   fd;                 /* -1 이면 빈 칸 */
    char  buf[BUFSZ];         /* 수신 버퍼 (줄 / 파일 바이트가 섞여 들어옴) */
    int   len;
    int   logged;             /* 로그인 했는가 */
    char  user[32];
    char  room[32];           /* "" 이면 로비 */
    FILE *fp;                 /* 업로드 받는 중이면 열린 파일 */
    long  remain;             /* 업로드로 앞으로 더 받아야 할 바이트 수 (0 이면 '줄 모드') */
    char  fpath[256];
    char  fname[128];
    long  fsize;
} client_t;

static client_t cl[MAX_CLIENTS];

/* ---------------------------------------------------------------- 송신 도우미 */
static void send_raw(int fd, const void *p, size_t n)
{
    const char *s = p;
    while (n > 0) {
        ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
        if (w <= 0) return;
        s += w; n -= w;
    }
}

/* printf 처럼 쓰는 "한 줄 보내기" (끝에 \n 자동) */
static void send_line(int fd, const char *fmt, ...)
{
    char out[BUFSZ];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, sizeof(out) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(out) - 2) n = sizeof(out) - 2;
    out[n++] = '\n';
    send_raw(fd, out, n);
}

/* 같은 방에 있는 모두에게 (except 가 -1 이 아니면 그 칸 제외). room 이 "" 면 로비 사람들 */
static void room_broadcast(const char *room, int except, const char *fmt, ...)
{
    char out[BUFSZ];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(out, sizeof(out) - 1, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(out) - 2) n = sizeof(out) - 2;
    out[n++] = '\n';
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (cl[i].fd >= 0 && cl[i].logged && i != except && !strcmp(cl[i].room, room))
            send_raw(cl[i].fd, out, n);
}

/* ---------------------------------------------------------------- 검증/사용자 DB */
/* 영문/숫자/_ . - 만 허용 (경로 조작 ../ 이나 공백, 명령 주입 방지) */
static int valid_name(const char *s, int maxlen)
{
    int n = strlen(s);
    if (n < 1 || n > maxlen) return 0;
    if (!strcmp(s, ".") || !strcmp(s, "..")) return 0;
    for (; *s; s++)
        if (!isalnum((unsigned char)*s) && *s != '_' && *s != '-' && *s != '.') return 0;
    return 1;
}

/* 비밀번호는 평문으로 저장하지 않고 해시(FNV-1a 64bit)로 저장.
 * 학습용 단순 해시이다. 실제 서비스는 bcrypt/argon2 + salt 를 써야 한다. */
static void hash_pw(const char *user, const char *pw, char out[17])
{
    unsigned long long h = 1469598103934665603ULL;
    char tmp[256];
    snprintf(tmp, sizeof(tmp), "%s:%s", user, pw);
    for (char *p = tmp; *p; p++) { h ^= (unsigned char)*p; h *= 1099511628211ULL; }
    snprintf(out, 17, "%016llx", h);
}

/* users.txt 에서 id 를 찾아 해시를 hashout 에 넣고 1 반환 (없으면 0) */
static int find_user(const char *id, char hashout[17])
{
    FILE *f = fopen(USERS_FILE, "r");
    if (!f) return 0;
    char u[64], h[64];
    int found = 0;
    while (fscanf(f, "%63s %63s", u, h) == 2)
        if (!strcmp(u, id)) { snprintf(hashout, 17, "%.16s", h); found = 1; break; }
    fclose(f);
    return found;
}

/* ---------------------------------------------------------------- 연결 정리 */
static void drop_client(int i)
{
    client_t *c = &cl[i];
    if (c->fp) { fclose(c->fp); remove(c->fpath); c->fp = NULL; }   /* 업로드 도중 끊기면 반쪽 파일 삭제 */
    if (c->logged) {
        printf("[서버] %s 접속 종료\n", c->user);
        room_broadcast(c->room, i, "SYS %s 님이 나갔습니다.", c->user);
    }
    close(c->fd);
    c->fd = -1; c->logged = 0; c->room[0] = '\0'; c->len = 0; c->remain = 0;
}

/* ---------------------------------------------------------------- 명령 처리 */
static void cmd_rooms(int i)
{
    char names[MAX_CLIENTS][32]; int cnt[MAX_CLIENTS], nr = 0;
    for (int k = 0; k < MAX_CLIENTS; k++) {
        if (cl[k].fd < 0 || !cl[k].logged || !cl[k].room[0]) continue;
        int j;
        for (j = 0; j < nr; j++) if (!strcmp(names[j], cl[k].room)) { cnt[j]++; break; }
        if (j == nr) { snprintf(names[nr], 32, "%s", cl[k].room); cnt[nr++] = 1; }
    }
    if (nr == 0) { send_line(cl[i].fd, "SYS 열려 있는 방이 없습니다. JOIN <방이름> 으로 만드세요."); return; }
    for (int j = 0; j < nr; j++) send_line(cl[i].fd, "SYS 방 %s (%d명)", names[j], cnt[j]);
}

static void cmd_users(int i)
{
    for (int k = 0; k < MAX_CLIENTS; k++)
        if (cl[k].fd >= 0 && cl[k].logged && !strcmp(cl[k].room, cl[i].room))
            send_line(cl[i].fd, "SYS 사용자 %s", cl[k].user);
}

static void cmd_files(int i)
{
    char dir[200];
    snprintf(dir, sizeof(dir), "uploads/%s", cl[i].room);
    DIR *d = opendir(dir);
    int n = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.') continue;
            char p[512]; struct stat st;
            snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
            if (stat(p, &st) == 0 && S_ISREG(st.st_mode)) { send_line(cl[i].fd, "SYS 파일 %s (%lld 바이트)", e->d_name, (long long)st.st_size); n++; }
        }
        closedir(d);
    }
    if (!n) send_line(cl[i].fd, "SYS 이 방에 올라온 파일이 없습니다.");
}

static void handle_line(int i, char *line)
{
    client_t *c = &cl[i];
    char cmd[16] = "", a1[256] = "", a2[256] = "";
    sscanf(line, "%15s %255s %255s", cmd, a1, a2);

    /* --- 로그인 전에 가능한 명령 --- */
    if (!strcmp(cmd, "REGISTER")) {
        char h[17], old[17];
        if (!valid_name(a1, 16) || strlen(a2) < 1 || strlen(a2) > 32) { send_line(c->fd, "ERR 아이디는 영문/숫자/_ 1~16자, 비밀번호 1~32자"); return; }
        if (find_user(a1, old)) { send_line(c->fd, "ERR 이미 있는 아이디입니다."); return; }
        hash_pw(a1, a2, h);
        FILE *f = fopen(USERS_FILE, "a");
        if (!f) { send_line(c->fd, "ERR 서버 저장 오류"); return; }
        fprintf(f, "%s %s\n", a1, h);
        fclose(f);
        printf("[서버] 가입: %s\n", a1);
        send_line(c->fd, "OK 가입 완료. 이제 LOGIN 하세요.");
        return;
    }
    if (!strcmp(cmd, "LOGIN")) {
        char h[17], saved[17];
        if (c->logged) { send_line(c->fd, "ERR 이미 로그인됨"); return; }
        if (!find_user(a1, saved)) { send_line(c->fd, "ERR 없는 아이디입니다."); return; }
        hash_pw(a1, a2, h);
        if (strcmp(h, saved) != 0) { send_line(c->fd, "ERR 비밀번호가 틀렸습니다."); return; }
        for (int k = 0; k < MAX_CLIENTS; k++)
            if (cl[k].fd >= 0 && cl[k].logged && !strcmp(cl[k].user, a1)) { send_line(c->fd, "ERR 이미 접속 중인 아이디입니다."); return; }
        c->logged = 1;
        snprintf(c->user, sizeof(c->user), "%s", a1);
        printf("[서버] 로그인: %s\n", c->user);
        send_line(c->fd, "OK %s 님 환영합니다. JOIN <방이름> 으로 입장하세요.", c->user);
        return;
    }
    if (!strcmp(cmd, "QUIT")) { drop_client(i); return; }

    if (!c->logged) { send_line(c->fd, "ERR 먼저 LOGIN 하세요."); return; }

    /* --- 로그인 후 명령 --- */
    if (!strcmp(cmd, "JOIN")) {
        if (!valid_name(a1, 20)) { send_line(c->fd, "ERR 방 이름은 영문/숫자/_ 1~20자"); return; }
        if (c->room[0]) room_broadcast(c->room, i, "SYS %s 님이 방을 나갔습니다.", c->user);
        snprintf(c->room, sizeof(c->room), "%s", a1);
        room_broadcast(c->room, i, "SYS %s 님이 입장했습니다.", c->user);
        send_line(c->fd, "OK 방 '%s' 에 입장했습니다.", c->room);
    } else if (!strcmp(cmd, "LEAVE")) {
        if (!c->room[0]) { send_line(c->fd, "ERR 방에 들어가 있지 않습니다."); return; }
        room_broadcast(c->room, i, "SYS %s 님이 방을 나갔습니다.", c->user);
        c->room[0] = '\0';
        send_line(c->fd, "OK 로비로 나왔습니다.");
    } else if (!strcmp(cmd, "ROOMS")) cmd_rooms(i);
    else if (!strcmp(cmd, "USERS")) cmd_users(i);
    else if (!strcmp(cmd, "FILES")) { if (!c->room[0]) send_line(c->fd, "ERR 방에 먼저 입장하세요."); else cmd_files(i); }
    else if (!strcmp(cmd, "MSG")) {
        if (!c->room[0]) { send_line(c->fd, "ERR 방에 먼저 입장하세요. (JOIN)"); return; }
        const char *text = line + 3;                         /* "MSG" 다음 */
        while (*text == ' ') text++;
        if (!*text) return;
        printf("[%s] %s: %s\n", c->room, c->user, text);
        room_broadcast(c->room, -1, "CHAT %s %s %s", c->room, c->user, text);   /* 보낸 사람 포함 전체 */
    } else if (!strcmp(cmd, "SEND")) {
        long size = atol(a2);
        if (size < 0 || size > MAX_FILE) { send_line(c->fd, "ERR 파일 크기 오류 (최대 20MB)"); return; }
        /* 거절하더라도, 클라이언트가 이미 보내고 있을 size 바이트는 "버려야" 한다.
         * 그렇지 않으면 파일 내용이 명령으로 해석되어 프로토콜이 어긋난다. -> fp 가 NULL 이고 remain>0 인 '버리기 모드' */
        if (!c->room[0] || !valid_name(a1, 100)) {
            send_line(c->fd, c->room[0] ? "ERR 파일명은 영문/숫자/_.- 만 가능" : "ERR 방에 먼저 입장하세요.");
            c->remain = size;
            return;
        }
        char dir[200];
        snprintf(dir, sizeof(dir), "uploads/%s", c->room);
        mkdir("uploads", 0755);
        mkdir(dir, 0755);
        snprintf(c->fpath, sizeof(c->fpath), "%s/%s", dir, a1);
        c->fp = fopen(c->fpath, "wb");
        if (!c->fp) { send_line(c->fd, "ERR 파일을 만들 수 없습니다."); c->remain = size; return; }
        snprintf(c->fname, sizeof(c->fname), "%s", a1);
        c->fsize = size;
        c->remain = size;                                    /* 이후 size 바이트는 '명령'이 아니라 파일 내용! */
        if (size == 0) {                                     /* 빈 파일은 바로 완료 */
            fclose(c->fp); c->fp = NULL;
            room_broadcast(c->room, -1, "FILE %s %s 0", c->user, c->fname);
        }
    } else if (!strcmp(cmd, "GET")) {
        if (!c->room[0]) { send_line(c->fd, "ERR 방에 먼저 입장하세요."); return; }
        if (!valid_name(a1, 100)) { send_line(c->fd, "ERR 잘못된 파일명"); return; }
        char path[400];
        snprintf(path, sizeof(path), "uploads/%s/%s", c->room, a1);
        FILE *f = fopen(path, "rb");
        if (!f) { send_line(c->fd, "ERR 그런 파일이 없습니다."); return; }
        fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
        send_line(c->fd, "DATA %s %ld", a1, size);           /* 헤더 한 줄 + 바로 이어서 바이트 */
        char chunk[4096]; size_t n;
        while ((n = fread(chunk, 1, sizeof(chunk), f)) > 0) send_raw(c->fd, chunk, n);
        fclose(f);
        printf("[서버] %s 가 %s/%s 다운로드\n", c->user, c->room, a1);
    } else {
        send_line(c->fd, "ERR 알 수 없는 명령: %s", cmd);
    }
}

/* ---------------------------------------------------------------- 수신 버퍼 처리
 * 버퍼에는 [명령 줄] 과 [파일 바이트] 가 섞여 도착할 수 있다.
 *   remain > 0  : 파일 바이트 모드 -> 남은 만큼 파일에 쓴다
 *   remain == 0 : 줄 모드        -> '\n' 까지를 한 명령으로 처리
 * 한 번의 read 에 "SEND ...\n" 과 파일 앞부분이 함께 올 수 있으므로 루프로 번갈아 처리한다. */
static void process_buffer(int i)
{
    client_t *c = &cl[i];
    for (;;) {
        if (c->fd < 0) return;                               /* 처리 중 연결이 정리됨 (QUIT 등) */
        if (c->remain > 0) {
            int take = c->len < c->remain ? c->len : (int)c->remain;
            if (take == 0) return;
            if (c->fp) fwrite(c->buf, 1, take, c->fp);       /* fp 가 NULL 이면 거절된 업로드 -> 그냥 버림 */
            memmove(c->buf, c->buf + take, c->len - take);
            c->len -= take; c->remain -= take;
            if (c->remain == 0 && c->fp) {                   /* 업로드 완료 */
                fclose(c->fp); c->fp = NULL;
                printf("[서버] %s 가 %s/%s (%ld바이트) 업로드\n", c->user, c->room, c->fname, c->fsize);
                room_broadcast(c->room, -1, "FILE %s %s %ld", c->user, c->fname, c->fsize);
            }
            continue;
        }
        char *nl = memchr(c->buf, '\n', c->len);
        if (!nl) {
            if (c->len >= BUFSZ) c->len = 0;                 /* 줄이 너무 길면 버림 */
            return;
        }
        *nl = '\0';
        if (nl > c->buf && nl[-1] == '\r') nl[-1] = '\0';
        handle_line(i, c->buf);
        if (c->fd < 0) return;
        int used = (int)(nl + 1 - c->buf);
        memmove(c->buf, c->buf + used, c->len - used);
        c->len -= used;
    }
}

int main(int argc, char *argv[])
{
    int port = argc > 1 ? atoi(argv[1]) : 9200;
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < MAX_CLIENTS; i++) cl[i].fd = -1;

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    int on = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY), .sin_port = htons(port) };
    if (bind(srv, (struct sockaddr *)&a, sizeof(a)) < 0) { perror("bind"); return 1; }
    listen(srv, 16);
    printf("[서버] 메신저 서버 시작, 포트 %d\n", port);

    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        int maxfd = srv;
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (cl[i].fd >= 0) { FD_SET(cl[i].fd, &rfds); if (cl[i].fd > maxfd) maxfd = cl[i].fd; }
        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) continue;

        if (FD_ISSET(srv, &rfds)) {
            int fd = accept(srv, NULL, NULL);
            int slot = -1;
            for (int i = 0; i < MAX_CLIENTS; i++) if (cl[i].fd < 0) { slot = i; break; }
            if (slot < 0) { send_line(fd, "ERR 서버가 가득 찼습니다."); close(fd); }
            else {
                memset(&cl[slot], 0, sizeof(cl[slot]));
                cl[slot].fd = fd;
                send_line(fd, "SYS 메신저 서버입니다. REGISTER <id> <pw> 또는 LOGIN <id> <pw>");
            }
        }
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (cl[i].fd < 0 || !FD_ISSET(cl[i].fd, &rfds)) continue;
            int n = read(cl[i].fd, cl[i].buf + cl[i].len, BUFSZ - cl[i].len);
            if (n <= 0) { drop_client(i); continue; }
            cl[i].len += n;
            process_buffer(i);
        }
    }
}
