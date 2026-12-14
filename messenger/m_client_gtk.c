/* m_client_gtk.c
 * 실습 5-10 (팀과제) iii : GTK4 GUI 메신저 클라이언트 (m_server 와 통신)
 *
 *   ┌ 접속줄 : 서버 [ ] 포트 [ ] 아이디 [ ] 비번 [ ]  [연결][가입][로그인]
 *   ├ 방 줄  : 방 [ ] [입장][나가기][방목록][사용자][파일목록]
 *   ├ 대화창 : GtkTextView (읽기 전용, 스크롤)
 *   ├ 파일줄 : [파일 보내기...]   받을 파일 [ ] [받기]
 *   └ 입력줄 : [ 메시지 ........................ ] [전송]
 *
 * 핵심 포인트: "소켓을 GTK 이벤트 루프에 끼워 넣기"
 *   GUI 프로그램은 g_application_run() 의 메인 루프가 돌고 있으므로 read() 에서 블록되면 화면이 멈춘다.
 *   -> g_unix_fd_add(fd, G_IO_IN, 콜백) 으로 "소켓에 읽을 데이터가 생기면 콜백을 불러 줘" 라고 등록한다.
 *      (5-6 에서 select 로 stdin 과 소켓을 함께 감시했던 것과 같은 아이디어를 GLib 이 대신 해준다.)
 *
 * 컴파일: gcc -Wall -o m_client_gtk m_client_gtk.c $(pkg-config --cflags --libs gtk4)
 */
#include <gtk/gtk.h>
#include <glib-unix.h>
#include <glib/gstdio.h>
#include <string.h>
#include <stdarg.h>
#include <unistd.h>
#include <netdb.h>
#include <sys/socket.h>

#define RXBUF (64 * 1024)
#define MAX_FILE (20L * 1024 * 1024)

typedef struct {
    GtkWidget *window;
    GtkWidget *host, *port, *id, *pw, *room, *msg, *recv_name;
    GtkTextBuffer *log;
    GtkWidget *logview;
    GtkTextMark *endmark;

    int   fd;                 /* -1 이면 연결 안 됨 */
    guint watch;              /* g_unix_fd_add 의 소스 id */
    char  rx[RXBUF];          /* 수신 버퍼 */
    int   rxlen;
    FILE *dl;                 /* 내려받는 중인 파일 */
    long  dl_remain;          /* 앞으로 더 받아야 할 바이트 */
    char  dl_name[128];
} App;

/* ------------------------------------------------------------ 대화창에 한 줄 추가 */
static void log_line(App *a, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *s = g_strdup_vprintf(fmt, ap);
    va_end(ap);

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(a->log, &end);
    gtk_text_buffer_insert(a->log, &end, s, -1);
    gtk_text_buffer_insert(a->log, &end, "\n", 1);
    gtk_text_buffer_move_mark(a->log, a->endmark, &end);
    gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(a->logview), a->endmark);   /* 맨 아래로 */
    g_free(s);
}

/* ------------------------------------------------------------ 송신 */
static gboolean send_all(App *a, const char *p, size_t n)
{
    while (n > 0) {
        ssize_t w = send(a->fd, p, n, MSG_NOSIGNAL);
        if (w <= 0) return FALSE;
        p += w; n -= w;
    }
    return TRUE;
}

/* 서버로 "한 줄 명령" 보내기 */
static gboolean send_cmd(App *a, const char *fmt, ...)
{
    if (a->fd < 0) { log_line(a, "※ 먼저 [연결] 하세요."); return FALSE; }
    va_list ap;
    va_start(ap, fmt);
    char *s = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    char *line = g_strdup_printf("%s\n", s);
    gboolean ok = send_all(a, line, strlen(line));
    g_free(s); g_free(line);
    return ok;
}

/* ------------------------------------------------------------ 수신 처리 */
static void disconnect_server(App *a)
{
    if (a->fd >= 0) { close(a->fd); a->fd = -1; }
    if (a->dl) { fclose(a->dl); a->dl = NULL; }
    a->dl_remain = 0;
    a->rxlen = 0;
    log_line(a, "※ 서버와 연결이 끊어졌습니다.");
}

/* 서버가 보낸 "한 줄" 해석 */
static void handle_server_line(App *a, char *line)
{
    char type[16] = "";
    int off = 0;
    sscanf(line, "%15s%n", type, &off);
    const char *rest = line + off;
    while (*rest == ' ') rest++;

    if (!strcmp(type, "CHAT")) {                       /* CHAT <방> <보낸이> <내용> */
        char room[64], user[64]; int o2 = 0;
        if (sscanf(rest, "%63s %63s%n", room, user, &o2) == 2) {
            const char *text = rest + o2;
            while (*text == ' ') text++;
            log_line(a, "[%s] %s : %s", room, user, text);
        }
    } else if (!strcmp(type, "FILE")) {                /* FILE <보낸이> <파일명> <크기> */
        char user[64], name[128]; long size;
        if (sscanf(rest, "%63s %127s %ld", user, name, &size) == 3) {
            log_line(a, "📎 %s 님이 파일을 올렸습니다: %s (%ld 바이트)  → 아래 [받기] 를 누르세요", user, name, size);
            gtk_editable_set_text(GTK_EDITABLE(a->recv_name), name);
        }
    } else if (!strcmp(type, "DATA")) {                /* DATA <파일명> <크기> 다음부터 크기만큼 '원시 바이트' */
        char name[128]; long size;
        if (sscanf(rest, "%127s %ld", name, &size) == 2) {
            g_mkdir_with_parents("downloads", 0755);
            char *path = g_strdup_printf("downloads/%s", name);
            a->dl = fopen(path, "wb");
            snprintf(a->dl_name, sizeof(a->dl_name), "%s", name);
            a->dl_remain = size;
            g_free(path);
            if (!a->dl) log_line(a, "※ downloads/%s 를 만들 수 없습니다.", name);
            else if (size == 0) { fclose(a->dl); a->dl = NULL; log_line(a, "✔ 받기 완료: downloads/%s", name); }
        }
    } else if (!strcmp(type, "OK")) {
        log_line(a, "✔ %s", rest);
    } else if (!strcmp(type, "ERR")) {
        log_line(a, "✖ %s", rest);
    } else if (!strcmp(type, "SYS")) {
        log_line(a, "※ %s", rest);
    } else {
        log_line(a, "%s", line);
    }
}

/* 서버가 보낸 바이트가 버퍼에 쌓였을 때: [줄] 과 [파일 바이트] 를 구분해서 소비 */
static void process_rx(App *a)
{
    for (;;) {
        if (a->dl_remain > 0) {                                  /* 파일 바이트 모드 */
            int take = a->rxlen < a->dl_remain ? a->rxlen : (int)a->dl_remain;
            if (take == 0) return;
            if (a->dl) fwrite(a->rx, 1, take, a->dl);
            memmove(a->rx, a->rx + take, a->rxlen - take);
            a->rxlen -= take; a->dl_remain -= take;
            if (a->dl_remain == 0 && a->dl) {
                fclose(a->dl); a->dl = NULL;
                log_line(a, "✔ 받기 완료: downloads/%s", a->dl_name);
            }
            continue;
        }
        char *nl = memchr(a->rx, '\n', a->rxlen);                /* 줄 모드 */
        if (!nl) { if (a->rxlen >= RXBUF) a->rxlen = 0; return; }
        *nl = '\0';
        if (nl > a->rx && nl[-1] == '\r') nl[-1] = '\0';
        handle_server_line(a, a->rx);
        int used = (int)(nl + 1 - a->rx);
        memmove(a->rx, a->rx + used, a->rxlen - used);
        a->rxlen -= used;
    }
}

/* GLib 이 "소켓에 읽을 게 있다" 고 알려줄 때 호출되는 콜백 (메인 루프 안에서 실행 -> 화면 안 멈춤) */
static gboolean on_socket_readable(gint fd, GIOCondition cond, gpointer data)
{
    App *a = data;
    int n = recv(fd, a->rx + a->rxlen, RXBUF - a->rxlen, 0);
    if (n <= 0) {
        a->watch = 0;
        disconnect_server(a);
        return G_SOURCE_REMOVE;                                  /* 감시 해제 */
    }
    a->rxlen += n;
    process_rx(a);
    return G_SOURCE_CONTINUE;                                    /* 계속 감시 */
}

/* ------------------------------------------------------------ 버튼 콜백 */
static gboolean ensure_connected(App *a)
{
    if (a->fd >= 0) return TRUE;
    const char *host = gtk_editable_get_text(GTK_EDITABLE(a->host));
    const char *port = gtk_editable_get_text(GTK_EDITABLE(a->port));

    struct addrinfo hints = { .ai_family = AF_INET, .ai_socktype = SOCK_STREAM }, *res;
    if (getaddrinfo(host, port, &hints, &res) != 0) { log_line(a, "✖ 주소를 찾을 수 없습니다: %s", host); return FALSE; }
    int fd = socket(res->ai_family, res->ai_socktype, 0);
    if (fd < 0 || connect(fd, res->ai_addr, res->ai_addrlen) < 0) {
        log_line(a, "✖ 서버 연결 실패 (%s:%s)", host, port);
        if (fd >= 0) close(fd);
        freeaddrinfo(res);
        return FALSE;
    }
    freeaddrinfo(res);
    a->fd = fd; a->rxlen = 0;
    a->watch = g_unix_fd_add(fd, G_IO_IN | G_IO_HUP | G_IO_ERR, on_socket_readable, a);
    log_line(a, "✔ 서버에 연결되었습니다.");
    return TRUE;
}

static void on_connect(GtkWidget *w, gpointer d) { ensure_connected(d); }

static void on_register(GtkWidget *w, gpointer d)
{
    App *a = d;
    if (!ensure_connected(a)) return;
    send_cmd(a, "REGISTER %s %s", gtk_editable_get_text(GTK_EDITABLE(a->id)), gtk_editable_get_text(GTK_EDITABLE(a->pw)));
}
static void on_login(GtkWidget *w, gpointer d)
{
    App *a = d;
    if (!ensure_connected(a)) return;
    send_cmd(a, "LOGIN %s %s", gtk_editable_get_text(GTK_EDITABLE(a->id)), gtk_editable_get_text(GTK_EDITABLE(a->pw)));
}
static void on_join(GtkWidget *w, gpointer d)  { App *a = d; send_cmd(a, "JOIN %s", gtk_editable_get_text(GTK_EDITABLE(a->room))); }
static void on_leave(GtkWidget *w, gpointer d) { send_cmd(d, "LEAVE"); }
static void on_rooms(GtkWidget *w, gpointer d) { send_cmd(d, "ROOMS"); }
static void on_users(GtkWidget *w, gpointer d) { send_cmd(d, "USERS"); }
static void on_files(GtkWidget *w, gpointer d) { send_cmd(d, "FILES"); }

static void on_send_msg(GtkWidget *w, gpointer d)
{
    App *a = d;
    const char *t = gtk_editable_get_text(GTK_EDITABLE(a->msg));
    if (!*t) return;
    if (send_cmd(a, "MSG %s", t)) gtk_editable_set_text(GTK_EDITABLE(a->msg), "");
}

static void on_download(GtkWidget *w, gpointer d)
{
    App *a = d;
    const char *name = gtk_editable_get_text(GTK_EDITABLE(a->recv_name));
    if (*name) send_cmd(a, "GET %s", name);
}

/* 파일 보내기: 파일 선택 대화상자 -> "SEND 이름 크기\n" + 파일 바이트 */
static void on_file_chosen(GObject *src, GAsyncResult *res, gpointer data)
{
    App *a = data;
    GFile *f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (!f) return;                                              /* 취소 */
    char *path = g_file_get_path(f);
    char *contents = NULL; gsize len = 0;
    if (g_file_get_contents(path, &contents, &len, NULL)) {
        if ((long)len > MAX_FILE) log_line(a, "✖ 20MB 를 넘는 파일은 보낼 수 없습니다.");
        else {
            /* 서버가 허용하는 문자(영문/숫자/_ . -) 외에는 '_' 로 바꿔 이름을 만든다 */
            char *base = g_path_get_basename(path);
            for (char *p = base; *p; p++)
                if (!g_ascii_isalnum(*p) && *p != '_' && *p != '-' && *p != '.') *p = '_';
            if (send_cmd(a, "SEND %s %lu", base, (unsigned long)len) && send_all(a, contents, len))
                log_line(a, "… 파일 전송: %s (%lu 바이트)", base, (unsigned long)len);
            g_free(base);
        }
        g_free(contents);
    } else log_line(a, "✖ 파일을 읽을 수 없습니다: %s", path);
    g_free(path); g_object_unref(f);
}
static void on_send_file(GtkWidget *w, gpointer d)
{
    App *a = d;
    if (a->fd < 0) { log_line(a, "※ 먼저 [연결] 하세요."); return; }
    GtkFileDialog *dlg = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dlg, "보낼 파일 선택");
    gtk_file_dialog_open(dlg, GTK_WINDOW(a->window), NULL, on_file_chosen, a);
    g_object_unref(dlg);
}

/* ------------------------------------------------------------ 화면 구성 도우미 */
static GtkWidget *add_btn(GtkWidget *row, const char *label, GCallback cb, App *a)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    g_signal_connect(b, "clicked", cb, a);
    gtk_box_append(GTK_BOX(row), b);
    return b;
}
static GtkWidget *add_entry(GtkWidget *row, const char *caption, const char *init, int width)
{
    gtk_box_append(GTK_BOX(row), gtk_label_new(caption));
    GtkWidget *e = gtk_entry_new();
    gtk_editable_set_text(GTK_EDITABLE(e), init);
    gtk_editable_set_width_chars(GTK_EDITABLE(e), width);
    gtk_box_append(GTK_BOX(row), e);
    return e;
}
static GtkWidget *new_row(GtkWidget *vbox)
{
    GtkWidget *r = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(vbox), r);
    return r;
}

static void on_window_destroy(GtkWidget *w, gpointer d)
{
    App *a = d;
    if (a->fd >= 0) { send_cmd(a, "QUIT"); close(a->fd); a->fd = -1; }
}

static void activate(GtkApplication *app, gpointer user_data)
{
    App *a = g_new0(App, 1);
    a->fd = -1;

    a->window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(a->window), "Lab3 메신저");
    gtk_window_set_default_size(GTK_WINDOW(a->window), 760, 520);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_set_margin_top(vbox, 8);   gtk_widget_set_margin_bottom(vbox, 8);
    gtk_widget_set_margin_start(vbox, 8); gtk_widget_set_margin_end(vbox, 8);

    /* 접속 줄 */
    GtkWidget *r1 = new_row(vbox);
    a->host = add_entry(r1, "서버", "127.0.0.1", 12);
    a->port = add_entry(r1, "포트", "9200", 5);
    a->id   = add_entry(r1, "아이디", "", 8);
    a->pw   = add_entry(r1, "비번", "", 8);
    gtk_entry_set_visibility(GTK_ENTRY(a->pw), FALSE);            /* 비밀번호는 ●●● 로 표시 */
    add_btn(r1, "연결", G_CALLBACK(on_connect), a);
    add_btn(r1, "가입", G_CALLBACK(on_register), a);
    add_btn(r1, "로그인", G_CALLBACK(on_login), a);

    /* 방 줄 */
    GtkWidget *r2 = new_row(vbox);
    a->room = add_entry(r2, "방", "lobby1", 10);
    add_btn(r2, "입장", G_CALLBACK(on_join), a);
    add_btn(r2, "나가기", G_CALLBACK(on_leave), a);
    add_btn(r2, "방목록", G_CALLBACK(on_rooms), a);
    add_btn(r2, "사용자", G_CALLBACK(on_users), a);
    add_btn(r2, "파일목록", G_CALLBACK(on_files), a);

    /* 대화창 */
    a->logview = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(a->logview), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(a->logview), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(a->logview), GTK_WRAP_WORD_CHAR);
    a->log = gtk_text_view_get_buffer(GTK_TEXT_VIEW(a->logview));
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(a->log, &end);
    a->endmark = gtk_text_buffer_create_mark(a->log, "end", &end, FALSE);
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), a->logview);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_box_append(GTK_BOX(vbox), scroll);

    /* 파일 줄 */
    GtkWidget *r3 = new_row(vbox);
    add_btn(r3, "파일 보내기...", G_CALLBACK(on_send_file), a);
    a->recv_name = add_entry(r3, "받을 파일", "", 18);
    add_btn(r3, "받기", G_CALLBACK(on_download), a);

    /* 입력 줄 */
    GtkWidget *r4 = new_row(vbox);
    a->msg = gtk_entry_new();
    gtk_widget_set_hexpand(a->msg, TRUE);
    gtk_box_append(GTK_BOX(r4), a->msg);
    add_btn(r4, "전송", G_CALLBACK(on_send_msg), a);
    g_signal_connect(a->msg, "activate", G_CALLBACK(on_send_msg), a);   /* 엔터로도 전송 */

    gtk_window_set_child(GTK_WINDOW(a->window), vbox);
    g_signal_connect(a->window, "destroy", G_CALLBACK(on_window_destroy), a);

    log_line(a, "※ [가입] → [로그인] → 방 이름 입력 후 [입장] 순서로 사용하세요.");
    gtk_window_present(GTK_WINDOW(a->window));
}

int main(int argc, char *argv[])
{
    GtkApplication *app = gtk_application_new("kr.ac.lab3.messenger", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return status;
}
