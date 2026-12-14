/* s1_echo_client.c
 * 실습 5-5: TCP 에코 클라이언트
 *   키보드로 한 줄 입력 -> 서버로 전송 -> 서버가 돌려준 문장 출력
 *
 * 사용법: ./s1_echo_client [서버IP=127.0.0.1] [포트=9000]
 * 컴파일: gcc -Wall -O2 -o s1_echo_client s1_echo_client.c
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
    const char *ip = argc > 1 ? argv[1] : "127.0.0.1";
    int port       = argc > 2 ? atoi(argv[2]) : 9000;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) { perror("socket"); return 1; }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(port);
    if (inet_pton(AF_INET, ip, &addr.sin_addr) != 1) { fprintf(stderr, "IP 주소 오류\n"); return 1; }

    /* 서버에 연결 요청 (3-way handshake) */
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { perror("connect"); return 1; }
    printf("[클라이언트] %s:%d 에 연결됨. 문장을 입력하세요 (Ctrl+D 로 종료)\n", ip, port);

    char line[1024], buf[1024];
    while (fgets(line, sizeof(line), stdin)) {
        if (write(fd, line, strlen(line)) < 0) break;
        ssize_t n = read(fd, buf, sizeof(buf) - 1);
        if (n <= 0) { printf("[클라이언트] 서버가 연결을 닫음\n"); break; }
        buf[n] = '\0';
        printf("echo: %s", buf);
    }
    close(fd);
    return 0;
}
