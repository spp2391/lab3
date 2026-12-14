/* g2_gtk_editor.c
 * 실습 5-9: GTK4 로 만든 간단한 파일(텍스트) 편집 프로그램
 *   기능: 새 문서 / 열기 / 저장 / 다른 이름으로 저장, 수정 여부 표시(*), 글자/줄 수 표시, 닫을 때 저장 확인
 *
 *   구조
 *     GtkApplicationWindow
 *      └ GtkBox(세로)
 *         ├ GtkBox(가로) : [새로 만들기][열기][저장][다른 이름으로 저장]   <- 도구 모음
 *         ├ GtkScrolledWindow
 *         │   └ GtkTextView  ──(내용 저장소)── GtkTextBuffer
 *         └ GtkLabel : 상태 표시줄
 *
 *   GtkTextView 는 "화면", GtkTextBuffer 는 "실제 글자 데이터". (MVC 의 View/Model 분리)
 *
 * 컴파일: gcc -Wall -o g2_gtk_editor g2_gtk_editor.c $(pkg-config --cflags --libs gtk4)
 * 실행:   ./g2_gtk_editor [열 파일]
 */
#include <gtk/gtk.h>

typedef struct {
    GtkWidget     *window;
    GtkTextBuffer *buffer;
    GtkWidget     *status;
    char          *path;        /* 현재 파일 경로 (NULL 이면 "제목 없음") */
    gboolean       modified;    /* 저장 이후 수정되었는가 */
} Editor;

/* ---------- 제목/상태 표시 갱신 ---------- */
static void update_ui(Editor *ed)
{
    char *base = ed->path ? g_path_get_basename(ed->path) : g_strdup("제목 없음");
    char *title = g_strdup_printf("%s%s - GTK 편집기", ed->modified ? "*" : "", base);
    gtk_window_set_title(GTK_WINDOW(ed->window), title);

    GtkTextIter it;
    gtk_text_buffer_get_iter_at_mark(ed->buffer, &it, gtk_text_buffer_get_insert(ed->buffer));
    char *st = g_strdup_printf("줄 %d, 열 %d   |   총 %d 글자   |   %s",
                               gtk_text_iter_get_line(&it) + 1, gtk_text_iter_get_line_offset(&it) + 1,
                               gtk_text_buffer_get_char_count(ed->buffer),
                               ed->path ? ed->path : "저장되지 않음");
    gtk_label_set_text(GTK_LABEL(ed->status), st);
    g_free(base); g_free(title); g_free(st);
}

/* 버퍼 내용이 바뀌거나 커서가 움직일 때 */
static void on_changed(GtkTextBuffer *buf, gpointer data)
{
    Editor *ed = data;
    ed->modified = TRUE;
    update_ui(ed);
}
static void on_cursor_moved(GObject *buf, GParamSpec *p, gpointer data) { update_ui(data); }

/* ---------- 파일 입출력 ---------- */
static void save_to(Editor *ed, const char *path)
{
    GtkTextIter s, e;
    gtk_text_buffer_get_bounds(ed->buffer, &s, &e);
    char *text = gtk_text_buffer_get_text(ed->buffer, &s, &e, FALSE);
    GError *err = NULL;
    if (g_file_set_contents(path, text, -1, &err)) {          /* 파일 전체를 한 번에 저장 */
        char *newp = g_strdup(path);      /* path 가 ed->path 자신일 수 있으므로 먼저 복사한 뒤 해제 */
        g_free(ed->path);
        ed->path = newp;
        ed->modified = FALSE;
    } else {
        g_printerr("저장 실패: %s\n", err->message);
        g_error_free(err);
    }
    g_free(text);
    update_ui(ed);
}

static void load_from(Editor *ed, const char *path)
{
    char *contents = NULL; gsize len = 0; GError *err = NULL;
    if (!g_file_get_contents(path, &contents, &len, &err)) {
        g_printerr("열기 실패: %s\n", err->message);
        g_error_free(err);
        return;
    }
    if (!g_utf8_validate(contents, len, NULL)) {              /* GtkTextBuffer 는 UTF-8 만 받는다 */
        g_printerr("UTF-8 텍스트 파일이 아닙니다.\n");
        g_free(contents);
        return;
    }
    g_signal_handlers_block_by_func(ed->buffer, on_changed, ed);   /* 불러오는 동안은 "수정됨" 처리 안 함 */
    gtk_text_buffer_set_text(ed->buffer, contents, len);
    g_signal_handlers_unblock_by_func(ed->buffer, on_changed, ed);
    g_free(contents);
    char *newp = g_strdup(path);          /* 위와 같은 이유: 복사 먼저, 해제는 나중 */
    g_free(ed->path);
    ed->path = newp;
    ed->modified = FALSE;
    update_ui(ed);
}

/* ---------- 파일 대화상자 (GtkFileDialog: 비동기 방식) ----------
 * gtk_file_dialog_open() 은 바로 돌아오고, 사용자가 선택을 마치면 *_finish 를 호출하는 콜백이 불린다. */
static void on_open_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Editor *ed = data;
    GFile *f = gtk_file_dialog_open_finish(GTK_FILE_DIALOG(src), res, NULL);   /* 취소 시 NULL */
    if (f) {
        char *p = g_file_get_path(f);
        load_from(ed, p);
        g_free(p); g_object_unref(f);
    }
}
static void on_saveas_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Editor *ed = data;
    GFile *f = gtk_file_dialog_save_finish(GTK_FILE_DIALOG(src), res, NULL);
    if (f) {
        char *p = g_file_get_path(f);
        save_to(ed, p);
        g_free(p); g_object_unref(f);
    }
}

static void do_save_as(Editor *ed)
{
    GtkFileDialog *d = gtk_file_dialog_new();
    gtk_file_dialog_set_title(d, "다른 이름으로 저장");
    gtk_file_dialog_save(d, GTK_WINDOW(ed->window), NULL, on_saveas_done, ed);
    g_object_unref(d);
}

/* ---------- 버튼 콜백 ---------- */
static void on_new(GtkWidget *b, gpointer data)
{
    Editor *ed = data;
    g_signal_handlers_block_by_func(ed->buffer, on_changed, ed);
    gtk_text_buffer_set_text(ed->buffer, "", 0);
    g_signal_handlers_unblock_by_func(ed->buffer, on_changed, ed);
    g_free(ed->path); ed->path = NULL; ed->modified = FALSE;
    update_ui(ed);
}
static void on_open(GtkWidget *b, gpointer data)
{
    Editor *ed = data;
    GtkFileDialog *d = gtk_file_dialog_new();
    gtk_file_dialog_set_title(d, "파일 열기");
    gtk_file_dialog_open(d, GTK_WINDOW(ed->window), NULL, on_open_done, ed);
    g_object_unref(d);
}
static void on_save(GtkWidget *b, gpointer data)
{
    Editor *ed = data;
    if (ed->path) save_to(ed, ed->path); else do_save_as(ed);     /* 처음 저장이면 이름을 물어봄 */
}
static void on_save_as(GtkWidget *b, gpointer data) { do_save_as(data); }

/* 창 닫기 요청: 수정 중이면 확인 대화상자 */
static void on_confirm_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Editor *ed = data;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src), res, NULL);
    if (choice == 1) {                         /* 저장 안 하고 닫기 */
        ed->modified = FALSE;
        gtk_window_destroy(GTK_WINDOW(ed->window));
    }                                          /* 0: 취소 -> 아무것도 안 함 */
}
static gboolean on_close_request(GtkWindow *w, gpointer data)
{
    Editor *ed = data;
    if (!ed->modified) return FALSE;           /* FALSE = 그대로 닫아도 좋음 */
    GtkAlertDialog *dlg = gtk_alert_dialog_new("저장하지 않은 변경 사항이 있습니다.");
    gtk_alert_dialog_set_detail(dlg, "그래도 닫을까요?");
    const char *labels[] = { "취소", "저장 안 하고 닫기", NULL };
    gtk_alert_dialog_set_buttons(dlg, labels);
    gtk_alert_dialog_set_cancel_button(dlg, 0);
    gtk_alert_dialog_choose(dlg, w, NULL, on_confirm_done, ed);
    g_object_unref(dlg);
    return TRUE;                               /* TRUE = 닫기 중단 (선택 결과에 따라 직접 닫음) */
}

/* ---------- 화면 구성 ---------- */
static GtkWidget *tool_button(const char *label, GCallback cb, Editor *ed, GtkWidget *bar)
{
    GtkWidget *b = gtk_button_new_with_label(label);
    g_signal_connect(b, "clicked", cb, ed);
    gtk_box_append(GTK_BOX(bar), b);
    return b;
}

static void activate(GtkApplication *app, gpointer user_data)
{
    Editor *ed = g_new0(Editor, 1);
    const char *initial = user_data;

    ed->window = gtk_application_window_new(app);
    gtk_window_set_default_size(GTK_WINDOW(ed->window), 640, 480);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);

    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_widget_set_margin_top(bar, 4); gtk_widget_set_margin_start(bar, 4);
    tool_button("새로 만들기", G_CALLBACK(on_new), ed, bar);
    tool_button("열기", G_CALLBACK(on_open), ed, bar);
    tool_button("저장", G_CALLBACK(on_save), ed, bar);
    tool_button("다른 이름으로 저장", G_CALLBACK(on_save_as), ed, bar);

    GtkWidget *view = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    ed->buffer = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));

    GtkWidget *scroll = gtk_scrolled_window_new();            /* 긴 글을 위한 스크롤 */
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_widget_set_vexpand(scroll, TRUE);

    ed->status = gtk_label_new("");
    gtk_label_set_xalign(GTK_LABEL(ed->status), 0);
    gtk_widget_set_margin_start(ed->status, 6);

    gtk_box_append(GTK_BOX(vbox), bar);
    gtk_box_append(GTK_BOX(vbox), scroll);
    gtk_box_append(GTK_BOX(vbox), ed->status);
    gtk_window_set_child(GTK_WINDOW(ed->window), vbox);

    g_signal_connect(ed->buffer, "changed", G_CALLBACK(on_changed), ed);                 /* 글 수정 */
    g_signal_connect(ed->buffer, "notify::cursor-position", G_CALLBACK(on_cursor_moved), ed); /* 커서 이동 */
    g_signal_connect(ed->window, "close-request", G_CALLBACK(on_close_request), ed);     /* 창 닫기 */

    if (initial) load_from(ed, initial);
    update_ui(ed);
    gtk_window_present(GTK_WINDOW(ed->window));
}

int main(int argc, char *argv[])
{
    /* 인자로 받은 파일 경로는 사용자 데이터로 activate 에 전달 (GApplication 의 자체 인자 처리를 피하려고 직접 보관) */
    const char *initial = argc > 1 ? argv[1] : NULL;
    GtkApplication *app = gtk_application_new("kr.ac.lab3.editor", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), (gpointer)initial);
    int status = g_application_run(G_APPLICATION(app), 1, argv);   /* argc=1 : 파일 인자를 GApplication 이 가로채지 않게 */
    g_object_unref(app);
    return status;
}
