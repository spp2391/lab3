/* s1_echo_server.c
 * 실습 5-5: TCP 소켓 기본 - 에코(echo) 서버
 *   서버 흐름:  socket() -> bind() -> listen() -> accept() -> read()/write() -> close()
 *   클라이언트: socket() -> connect() -> write()/read() -> close()
 *
 * 사용법: ./s1_echo_server [포트=9000]
 * 컴파일: gcc -Wall -O2 -o s1_echo_server s1_echo_server.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <netinet/in.h>

int main(int argc, char *argv[])
{
    int port = argc > 1 ? atoi(argv[1]) : 9000;

    /* 1) 소켓 만들기: AF_INET(IPv4) + SOCK_STREAM(TCP) */
    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return 1; }

    /* 서버를 껐다 켤 때 "Address already in use" 오류가 나지 않게 함 */
    int on = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));

    /* 2) 주소 지정: 모든 네트워크 카드(INADDR_ANY) 의 port 번호.
     *    htons/htonl : 호스트 바이트 순서 -> 네트워크 바이트 순서(빅 엔디안) */
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(port);
    if (bind(srv, (struct sockaddr *)&addr, sizeof(addr)) < 0) { perror("bind"); return 1; }

    /* 3) 연결 요청을 받을 수 있는 상태로 전환 (대기열 길이 5) */
    if (listen(srv, 5) < 0) { perror("listen"); return 1; }
    printf("[서버] 포트 %d 에서 대기 중...\n", port);

    for (;;) {
        struct sockaddr_in cli;
        socklen_t len = sizeof(cli);

        /* 4) 클라이언트가 connect 할 때까지 잠든다. 오면 "그 클라이언트 전용" 새 소켓 fd 반환 */
        int fd = accept(srv, (struct sockaddr *)&cli, &len);
        if (fd < 0) { perror("accept"); continue; }
        printf("[서버] 접속: %s:%d\n", inet_ntoa(cli.sin_addr), ntohs(cli.sin_port));

        /* 5) 받은 만큼 그대로 돌려보낸다. read 가 0 이면 상대가 연결을 닫은 것 */
        char buf[1024];
        ssize_t n;
        while ((n = read(fd, buf, sizeof(buf))) > 0)
            if (write(fd, buf, n) < 0) break;

        printf("[서버] 접속 종료\n");
        close(fd);
    }
}
