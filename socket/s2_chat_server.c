/* s2_chat_server.c
 * 실습 5-6: select() 를 이용해 "한 프로세스, 한 쓰레드" 로 다중 클라이언트를 처리하는 채팅 서버
 *
 *   핵심 아이디어: 여러 소켓을 한꺼번에 감시하다가, "읽을 게 생긴" 소켓만 처리한다.
 *     - 리스닝 소켓이 읽기 가능   -> 새 손님 도착 -> accept()
 *     - 클라이언트 소켓이 읽기 가능 -> 메시지 도착 -> read() 후 모두에게 전달(broadcast)
 *
 * 사용법: ./s2_chat_server [포트=9100]
 * 컴파일: gcc -Wall -O2 -o s2_chat_server s2_chat_server.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>

#define MAX_CLIENTS 64
#define BUF 1024

typedef struct {
    int  fd;               /* -1 이면 빈 칸 */
    char name[32];         /* 대화명 (처음엔 "손님N") */
    char buf[BUF];         /* 줄 단위로 자르기 위한 수신 버퍼 */
    int  len;
} client_t;

static client_t cl[MAX_CLIENTS];

/* fd 로 문자열 전체를 보낸다 (write 는 일부만 보낼 수 있으므로 반복) */
static void send_all(int fd, const char *s)
{
    size_t left = strlen(s);
    while (left > 0) {
        ssize_t n = send(fd, s, left, MSG_NOSIGNAL);   /* 상대가 끊겨도 SIGPIPE 로 죽지 않게 */
        if (n <= 0) return;
        s += n; left -= n;
    }
}

/* except 번 칸을 제외한 모든 접속자에게 전송 */
static void broadcast(const char *msg, int except)
{
    for (int i = 0; i < MAX_CLIENTS; i++)
        if (cl[i].fd >= 0 && i != except) send_all(cl[i].fd, msg);
}

static void drop_client(int i)
{
    char msg[128];
    snprintf(msg, sizeof(msg), "* %s 님이 나갔습니다.\n", cl[i].name);
    printf("[서버] %s", msg);
    close(cl[i].fd);
    cl[i].fd = -1;
    broadcast(msg, -1);
}

/* 한 줄(line) 이 완성되었을 때 처리 */
static void handle_line(int i, char *line)
{
    char msg[BUF + 64];
    if (strncmp(line, "/nick ", 6) == 0) {                      /* 대화명 변경 명령 */
        snprintf(msg, sizeof(msg), "* %s 님이 %s 로 이름을 바꿨습니다.\n", cl[i].name, line + 6);
        snprintf(cl[i].name, sizeof(cl[i].name), "%s", line + 6);
        broadcast(msg, -1);
    } else if (strcmp(line, "/who") == 0) {                      /* 접속자 목록 */
        send_all(cl[i].fd, "* 접속자:");
        for (int k = 0; k < MAX_CLIENTS; k++)
            if (cl[k].fd >= 0) { send_all(cl[i].fd, " "); send_all(cl[i].fd, cl[k].name); }
        send_all(cl[i].fd, "\n");
    } else if (line[0] != '\0') {
        snprintf(msg, sizeof(msg), "[%s] %s\n", cl[i].name, line);
        printf("[서버] %s", msg);
        broadcast(msg, i);                                        /* 보낸 사람 제외 */
    }
}

int main(int argc, char *argv[])
{
    int port = argc > 1 ? atoi(argv[1]) : 9100;
    setvbuf(stdout, NULL, _IOLBF, 0);
    signal(SIGPIPE, SIG_IGN);
    for (int i = 0; i < MAX_CLIENTS; i++) cl[i].fd = -1;

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    int on = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY), .sin_port = htons(port) };
    if (bind(srv, (struct sockaddr *)&a, sizeof(a)) < 0) { perror("bind"); return 1; }
    listen(srv, 16);
    printf("[서버] select 채팅 서버 시작, 포트 %d\n", port);

    int guest = 0;
    for (;;) {
        /* 매 반복마다 감시할 fd 집합을 새로 만든다 (select 가 집합을 덮어쓰기 때문) */
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(srv, &rfds);
        int maxfd = srv;
        for (int i = 0; i < MAX_CLIENTS; i++)
            if (cl[i].fd >= 0) { FD_SET(cl[i].fd, &rfds); if (cl[i].fd > maxfd) maxfd = cl[i].fd; }

        /* 감시 대상 중 하나라도 읽기 가능해질 때까지 잠듦. 첫 인자는 "가장 큰 fd + 1" */
        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) { perror("select"); break; }

        /* (1) 새 접속 */
        if (FD_ISSET(srv, &rfds)) {
            int fd = accept(srv, NULL, NULL);
            int slot = -1;
            for (int i = 0; i < MAX_CLIENTS; i++) if (cl[i].fd < 0) { slot = i; break; }
            if (slot < 0) { send_all(fd, "서버가 가득 찼습니다.\n"); close(fd); }
            else {
                cl[slot].fd = fd; cl[slot].len = 0;
                snprintf(cl[slot].name, sizeof(cl[slot].name), "손님%d", ++guest);
                char msg[128];
                snprintf(msg, sizeof(msg), "* %s 님이 입장했습니다. (/nick 이름, /who 사용 가능)\n", cl[slot].name);
                printf("[서버] %s", msg);
                broadcast(msg, -1);
            }
        }

        /* (2) 기존 클라이언트의 메시지 */
        for (int i = 0; i < MAX_CLIENTS; i++) {
            if (cl[i].fd < 0 || !FD_ISSET(cl[i].fd, &rfds)) continue;

            int n = read(cl[i].fd, cl[i].buf + cl[i].len, BUF - 1 - cl[i].len);
            if (n <= 0) { drop_client(i); continue; }            /* 0: 상대가 정상 종료, <0: 오류 */
            cl[i].len += n;
            cl[i].buf[cl[i].len] = '\0';

            /* TCP 는 "바이트 스트림" -> 메시지 경계가 없으므로 '\n' 으로 직접 잘라야 한다 */
            char *nl;
            while ((nl = strchr(cl[i].buf, '\n')) != NULL) {
                *nl = '\0';
                if (nl > cl[i].buf && nl[-1] == '\r') nl[-1] = '\0';
                handle_line(i, cl[i].buf);
                int rest = cl[i].len - (int)(nl + 1 - cl[i].buf);
                memmove(cl[i].buf, nl + 1, rest);
                cl[i].len = rest;
                cl[i].buf[rest] = '\0';
            }
            if (cl[i].len >= BUF - 1) cl[i].len = 0;             /* 너무 긴 줄은 버림 */
        }
    }
    return 0;
}
