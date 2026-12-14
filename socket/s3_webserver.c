/* s3_webserver.c
 * 실습 5-7: TCP 소켓으로 만든 간단한 웹서버 (HTTP/1.0 방식, 요청 1개당 연결 1개)
 *   - GET  : 정적 파일 전송  (예: GET /index.html)
 *   - GET/POST + CGI : /cgi-bin/ 아래 프로그램을 실행하고 그 출력을 응답으로 전달
 *   - 연결마다 fork() 한 자식 프로세스가 처리 -> 여러 브라우저 동시 접속 가능
 *
 * 사용법: ./s3_webserver [포트=8080] [문서루트=./www]
 * 테스트: 브라우저에서 http://localhost:8080/   또는   curl -v http://localhost:8080/
 * 컴파일: gcc -Wall -O2 -o s3_webserver s3_webserver.c
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#define MAX_BODY (1 << 20)          /* POST 본문 최대 1MB */

static const char *docroot = "./www";

/* ---------- 도우미 ---------- */
static void send_all(int fd, const void *p, size_t n)
{
    const char *s = p;
    while (n > 0) {
        ssize_t w = send(fd, s, n, MSG_NOSIGNAL);
        if (w <= 0) return;
        s += w; n -= w;
    }
}

/* 상태줄 + 기본 헤더 + 본문 전송 */
static void send_response(int fd, int code, const char *status, const char *ctype,
                          const char *body, size_t len)
{
    char head[256];
    int h = snprintf(head, sizeof(head),
        "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
        code, status, ctype, len);
    send_all(fd, head, h);
    send_all(fd, body, len);
}

static void send_error(int fd, int code, const char *status)
{
    char body[256];
    int n = snprintf(body, sizeof(body),
        "<html><body><h1>%d %s</h1></body></html>\n", code, status);
    send_response(fd, code, status, "text/html; charset=utf-8", body, n);
}

/* 확장자로 Content-Type 결정 */
static const char *mime(const char *path)
{
    const char *dot = strrchr(path, '.');
    if (!dot) return "application/octet-stream";
    if (!strcmp(dot, ".html") || !strcmp(dot, ".htm")) return "text/html; charset=utf-8";
    if (!strcmp(dot, ".txt"))  return "text/plain; charset=utf-8";
    if (!strcmp(dot, ".css"))  return "text/css";
    if (!strcmp(dot, ".js"))   return "application/javascript";
    if (!strcmp(dot, ".png"))  return "image/png";
    if (!strcmp(dot, ".jpg") || !strcmp(dot, ".jpeg")) return "image/jpeg";
    if (!strcmp(dot, ".gif"))  return "image/gif";
    return "application/octet-stream";
}

/* "%41" 같은 퍼센트 인코딩 해제 (URL 경로용) */
static void url_decode(char *s)
{
    char *o = s;
    for (; *s; s++) {
        if (*s == '%' && s[1] && s[2]) {
            char hex[3] = { s[1], s[2], 0 };
            *o++ = (char)strtol(hex, NULL, 16);
            s += 2;
        } else *o++ = *s;
    }
    *o = '\0';
}

/* ---------- 정적 파일 ---------- */
static void serve_file(int fd, const char *path, int head_only)
{
    struct stat st;
    if (stat(path, &st) < 0 || !S_ISREG(st.st_mode)) { send_error(fd, 404, "Not Found"); return; }
    FILE *fp = fopen(path, "rb");
    if (!fp) { send_error(fd, 403, "Forbidden"); return; }

    char head[256];
    int h = snprintf(head, sizeof(head),
        "HTTP/1.0 200 OK\r\nContent-Type: %s\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n",
        mime(path), (long long)st.st_size);
    send_all(fd, head, h);
    if (!head_only) {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), fp)) > 0) send_all(fd, buf, n);
    }
    fclose(fp);
}

/* ---------- CGI ----------
 * CGI(Common Gateway Interface) 규칙:
 *   - 요청 정보는 "환경변수" 로 전달   (REQUEST_METHOD, QUERY_STRING, CONTENT_LENGTH ...)
 *   - POST 본문은 CGI 프로그램의 "표준입력" 으로 전달
 *   - CGI 프로그램은 "표준출력" 에 [헤더 줄들] + 빈 줄 + [본문] 을 출력
 */
static void run_cgi(int fd, const char *method, const char *script_path, const char *script_name,
                    const char *query, const char *ctype, const char *body, int body_len)
{
    int in_pipe[2], out_pipe[2];                 /* 서버->CGI(stdin), CGI->서버(stdout) */
    if (pipe(in_pipe) < 0 || pipe(out_pipe) < 0) { send_error(fd, 500, "Internal Server Error"); return; }

    pid_t pid = fork();
    if (pid < 0) { send_error(fd, 500, "Internal Server Error"); return; }

    if (pid == 0) {                              /* ---- 자식: CGI 프로그램으로 변신 ---- */
        dup2(in_pipe[0], STDIN_FILENO);          /* 파이프를 표준입출력 자리에 끼워 넣기 */
        dup2(out_pipe[1], STDOUT_FILENO);
        close(in_pipe[0]); close(in_pipe[1]); close(out_pipe[0]); close(out_pipe[1]);
        close(fd);

        char clen[32];
        snprintf(clen, sizeof(clen), "%d", body_len);
        setenv("GATEWAY_INTERFACE", "CGI/1.1", 1);
        setenv("REQUEST_METHOD", method, 1);
        setenv("QUERY_STRING", query, 1);
        setenv("SCRIPT_NAME", script_name, 1);
        setenv("CONTENT_LENGTH", clen, 1);
        setenv("CONTENT_TYPE", ctype, 1);
        setenv("SERVER_SOFTWARE", "lab3-tiny-httpd/1.0", 1);
        execl(script_path, script_path, (char *)NULL);   /* 성공하면 돌아오지 않음 */
        _exit(127);
    }

    /* ---- 부모(서버) ---- */
    close(in_pipe[0]); close(out_pipe[1]);
    if (body_len > 0 && write(in_pipe[1], body, body_len) < 0) perror("write cgi");  /* POST 본문을 CGI stdin 으로 */
    close(in_pipe[1]);                                    /* EOF 를 알려줌 */

    /* CGI 출력을 전부 모은다 */
    size_t cap = 4096, len = 0;
    char *out = malloc(cap);
    ssize_t n;
    while ((n = read(out_pipe[0], out + len, cap - len)) > 0) {
        len += n;
        if (len == cap) { cap *= 2; out = realloc(out, cap); }
    }
    close(out_pipe[0]);
    int status;
    waitpid(pid, &status, 0);

    if (len == 0) { send_error(fd, 500, "CGI produced no output"); free(out); return; }

    /* 헤더/본문 분리: 첫 빈 줄(\n\n 또는 \r\n\r\n) 기준 */
    char *sep = NULL; int seplen = 0;
    for (size_t i = 0; i + 1 < len; i++) {
        if (out[i] == '\n' && out[i + 1] == '\n') { sep = out + i; seplen = 2; break; }
        if (i + 3 < len && !memcmp(out + i, "\r\n\r\n", 4)) { sep = out + i; seplen = 4; break; }
    }
    if (!sep) { send_error(fd, 500, "Bad CGI output"); free(out); return; }

    /* CGI 헤더 중 Content-Type / Status 만 해석 */
    char ct[128] = "text/html; charset=utf-8";
    int code = 200; char stext[32] = "OK";
    *sep = '\0';
    for (char *line = strtok(out, "\r\n"); line; line = strtok(NULL, "\r\n")) {
        if (!strncasecmp(line, "Content-Type:", 13)) {
            const char *v = line + 13; while (*v == ' ') v++;
            snprintf(ct, sizeof(ct), "%s", v);
        } else if (!strncasecmp(line, "Status:", 7)) {
            sscanf(line + 7, "%d %31[^\r\n]", &code, stext);
        }
    }
    char *cgi_body = sep + seplen;
    send_response(fd, code, stext, ct, cgi_body, out + len - cgi_body);
    free(out);
}

/* ---------- 요청 1개 처리 ---------- */
static void handle_client(int fd)
{
    /* 1) 헤더 끝(빈 줄)까지 읽는다 */
    char req[8192];
    int len = 0, hdr_end = -1;
    while (len < (int)sizeof(req) - 1) {
        ssize_t n = recv(fd, req + len, sizeof(req) - 1 - len, 0);
        if (n <= 0) break;
        len += n;
        req[len] = '\0';
        char *p = strstr(req, "\r\n\r\n");
        if (p) { hdr_end = (int)(p - req) + 4; break; }
    }
    if (hdr_end < 0) { send_error(fd, 400, "Bad Request"); return; }

    /* 2) 요청줄 분석:  METHOD SP URI SP VERSION */
    char method[16], uri[1024], version[16];
    if (sscanf(req, "%15s %1023s %15s", method, uri, version) != 3) { send_error(fd, 400, "Bad Request"); return; }
    printf("[웹서버 pid=%d] %s %s\n", getpid(), method, uri);

    int is_get = !strcmp(method, "GET"), is_post = !strcmp(method, "POST"), is_head = !strcmp(method, "HEAD");
    if (!is_get && !is_post && !is_head) { send_error(fd, 405, "Method Not Allowed"); return; }

    /* 3) 헤더에서 Content-Length / Content-Type 찾기 */
    int content_length = 0;
    char ctype[128] = "";
    char *h = strstr(req, "\r\n");
    for (char *line = h ? h + 2 : NULL; line && line < req + hdr_end - 2; ) {
        char *eol = strstr(line, "\r\n");
        if (!eol) break;
        if (!strncasecmp(line, "Content-Length:", 15)) content_length = atoi(line + 15);
        else if (!strncasecmp(line, "Content-Type:", 13)) {
            const char *v = line + 13; while (*v == ' ') v++;
            snprintf(ctype, sizeof(ctype), "%.*s", (int)(eol - v), v);
        }
        line = eol + 2;
    }
    if (content_length < 0 || content_length > MAX_BODY) { send_error(fd, 413, "Payload Too Large"); return; }

    /* 4) POST 본문 읽기: 헤더를 읽다가 이미 같이 온 부분 + 모자란 만큼 추가 수신 */
    char *body = malloc(content_length + 1);
    int have = len - hdr_end;
    if (have > content_length) have = content_length;
    memcpy(body, req + hdr_end, have);
    while (have < content_length) {
        ssize_t n = recv(fd, body + have, content_length - have, 0);
        if (n <= 0) break;
        have += n;
    }
    body[have] = '\0';

    /* 5) URI 를 경로와 쿼리스트링(?a=1&b=2) 으로 분리 */
    char *query = strchr(uri, '?');
    if (query) *query++ = '\0'; else query = "";
    url_decode(uri);

    /* 보안: ".." 로 문서루트 밖으로 나가려는 시도 차단 (디렉터리 탈출 방지) */
    if (strstr(uri, "..") || uri[0] != '/') { send_error(fd, 403, "Forbidden"); free(body); return; }

    char path[1200];
    snprintf(path, sizeof(path), "%s%s%s", docroot, uri, uri[strlen(uri) - 1] == '/' ? "index.html" : "");

    /* 6) CGI 인가 정적 파일인가 */
    if (!strncmp(uri, "/cgi-bin/", 9)) {
        if (access(path, X_OK) != 0) send_error(fd, 404, "Not Found");
        else run_cgi(fd, method, path, uri, query, ctype, body, have);
    } else if (is_post) {
        /* CGI 가 아닌 곳에 POST: 받은 본문을 그대로 보여주는 간단한 응답 */
        char msg[2048];
        int n = snprintf(msg, sizeof(msg),
            "<html><meta charset=utf-8><body><h2>POST 받음</h2><pre>%.1500s</pre></body></html>\n", body);
        send_response(fd, 200, "OK", "text/html; charset=utf-8", msg, n);
    } else {
        serve_file(fd, path, is_head);
    }
    free(body);
}

int main(int argc, char *argv[])
{
    int port = argc > 1 ? atoi(argv[1]) : 8080;
    if (argc > 2) docroot = argv[2];

    setvbuf(stdout, NULL, _IOLBF, 0);   /* 로그가 파일로 리다이렉트돼도 줄 단위로 바로 출력 */
    signal(SIGCHLD, SIG_IGN);      /* 끝난 자식이 좀비로 남지 않게 자동 회수 */
    signal(SIGPIPE, SIG_IGN);

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    int on = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY), .sin_port = htons(port) };
    if (bind(srv, (struct sockaddr *)&a, sizeof(a)) < 0) { perror("bind"); return 1; }
    listen(srv, 16);
    printf("[웹서버] http://localhost:%d/  (문서루트 %s)\n", port, docroot);

    for (;;) {
        int fd = accept(srv, NULL, NULL);
        if (fd < 0) { if (errno == EINTR) continue; perror("accept"); continue; }
        if (fork() == 0) {         /* 자식: 이 연결만 담당 */
            close(srv);
            handle_client(fd);
            close(fd);
            _exit(0);
        }
        close(fd);                 /* 부모: 연결 소켓은 자식이 갖고 있으므로 닫고 다음 손님 대기 */
    }
}
