/* g1_gtk_basic.c
 * 실습 5-8: GTK4 기본 - 윈도우, 박스(레이아웃), 라벨, 입력창, 버튼, 시그널/콜백
 *
 *   [ 이름: ________ ]            <- GtkEntry (엔터 쳐도 "activate" 시그널)
 *   [ 인사하기 ] [ 숫자 +1 ]      <- GtkButton ("clicked" 시그널)
 *   안녕하세요, ...               <- GtkLabel
 *
 * GTK 는 "이벤트 기반(event-driven)" : 프로그램이 직접 흐름을 끌고 가는 대신
 * g_application_run() 이 이벤트 루프를 돌며 "클릭", "키 입력" 이 오면 우리가 등록한 콜백 함수를 불러준다.
 *
 * 컴파일: gcc -Wall -o g1_gtk_basic g1_gtk_basic.c $(pkg-config --cflags --libs gtk4)
 */
#include <gtk/gtk.h>

/* 여러 콜백이 함께 쓰는 위젯들을 묶은 구조체 (콜백의 data 인자로 넘긴다) */
typedef struct {
    GtkWidget *entry;
    GtkWidget *label;
    int        count;
} Widgets;

/* "인사하기" 버튼 / 엔터 입력 시 호출되는 콜백 */
static void on_greet(GtkWidget *widget, gpointer data)
{
    Widgets *w = data;
    const char *name = gtk_editable_get_text(GTK_EDITABLE(w->entry));   /* 입력창의 글자 읽기 */
    char msg[256];
    snprintf(msg, sizeof(msg), "안녕하세요, %s 님!", *name ? name : "손님");
    gtk_label_set_text(GTK_LABEL(w->label), msg);                        /* 라벨 글자 바꾸기 */
}

/* "숫자 +1" 버튼 콜백 */
static void on_count(GtkWidget *widget, gpointer data)
{
    Widgets *w = data;
    char msg[64];
    snprintf(msg, sizeof(msg), "버튼을 %d 번 눌렀습니다.", ++w->count);
    gtk_label_set_text(GTK_LABEL(w->label), msg);
}

/* 응용 프로그램이 시작(activate)될 때 한 번 호출 : 화면(위젯 트리)을 만든다 */
static void activate(GtkApplication *app, gpointer user_data)
{
    Widgets *w = g_new0(Widgets, 1);

    GtkWidget *window = gtk_application_window_new(app);          /* 1) 메인 윈도우 */
    gtk_window_set_title(GTK_WINDOW(window), "GTK 기본 예제");
    gtk_window_set_default_size(GTK_WINDOW(window), 320, 160);

    /* 2) 레이아웃: 세로 박스 안에 [가로박스(입력)] [가로박스(버튼)] [라벨] 을 차례로 */
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_margin_top(vbox, 12);    gtk_widget_set_margin_bottom(vbox, 12);
    gtk_widget_set_margin_start(vbox, 12);  gtk_widget_set_margin_end(vbox, 12);

    GtkWidget *row1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    w->entry = gtk_entry_new();
    gtk_widget_set_hexpand(w->entry, TRUE);                       /* 남는 가로 공간을 차지 */
    gtk_box_append(GTK_BOX(row1), gtk_label_new("이름:"));
    gtk_box_append(GTK_BOX(row1), w->entry);

    GtkWidget *row2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    GtkWidget *b1 = gtk_button_new_with_label("인사하기");
    GtkWidget *b2 = gtk_button_new_with_label("숫자 +1");
    gtk_box_append(GTK_BOX(row2), b1);
    gtk_box_append(GTK_BOX(row2), b2);

    w->label = gtk_label_new("이름을 입력하고 버튼을 눌러 보세요.");
    gtk_widget_set_vexpand(w->label, TRUE);

    gtk_box_append(GTK_BOX(vbox), row1);
    gtk_box_append(GTK_BOX(vbox), row2);
    gtk_box_append(GTK_BOX(vbox), w->label);
    gtk_window_set_child(GTK_WINDOW(window), vbox);               /* 윈도우의 "자식" 으로 설치 */

    /* 3) 시그널 연결: (위젯, 시그널 이름, 콜백 함수, 콜백에 넘길 데이터) */
    g_signal_connect(b1, "clicked", G_CALLBACK(on_greet), w);
    g_signal_connect(b2, "clicked", G_CALLBACK(on_count), w);
    g_signal_connect(w->entry, "activate", G_CALLBACK(on_greet), w);   /* 엔터키 */

    gtk_window_present(GTK_WINDOW(window));                       /* 4) 화면에 표시 */
}

int main(int argc, char *argv[])
{
    GtkApplication *app = gtk_application_new("kr.ac.lab3.gtkbasic", G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(app), argc, argv);   /* 이벤트 루프 */
    g_object_unref(app);
    return status;
}
