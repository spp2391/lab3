/* s2_chat_client.c
 * 실습 5-6: 채팅 클라이언트
 *   "키보드 입력(stdin)" 과 "서버가 보낸 메시지(소켓)" 를 동시에 기다려야 하므로 select 를 쓴다.
 *   (fgets 로 키보드만 기다리면 그동안 남이 보낸 메시지를 출력할 수 없다.)
 *
 * 사용법: ./s2_chat_client [서버IP=127.0.0.1] [포트=9100]
 * 컴파일: gcc -Wall -O2 -o s2_chat_client s2_chat_client.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <netinet/in.h>

int main(int argc, char *argv[])
{
    const char *ip = argc > 1 ? argv[1] : "127.0.0.1";
    int port       = argc > 2 ? atoi(argv[2]) : 9100;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
    inet_pton(AF_INET, ip, &a.sin_addr);
    if (connect(fd, (struct sockaddr *)&a, sizeof(a)) < 0) { perror("connect"); return 1; }
    printf("연결되었습니다. 메시지를 입력하세요. (/nick 이름, /who, Ctrl+D 종료)\n");

    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);          /* 감시 1: 키보드 */
        FD_SET(fd, &rfds);                    /* 감시 2: 서버 */
        int maxfd = fd > STDIN_FILENO ? fd : STDIN_FILENO;

        if (select(maxfd + 1, &rfds, NULL, NULL, NULL) < 0) { perror("select"); break; }

        char buf[1024];
        if (FD_ISSET(STDIN_FILENO, &rfds)) {              /* 내가 입력함 -> 서버로 */
            if (!fgets(buf, sizeof(buf), stdin)) break;   /* Ctrl+D */
            if (write(fd, buf, strlen(buf)) < 0) break;
        }
        if (FD_ISSET(fd, &rfds)) {                        /* 서버가 보냄 -> 화면으로 */
            ssize_t n = read(fd, buf, sizeof(buf) - 1);
            if (n <= 0) { printf("서버와의 연결이 끊어졌습니다.\n"); break; }
            buf[n] = '\0';
            fputs(buf, stdout);
            fflush(stdout);
        }
    }
    close(fd);
    return 0;
}
