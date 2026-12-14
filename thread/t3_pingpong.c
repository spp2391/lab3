/* t3_pingpong.c
 * 실습 5-4: 부모/자식 쓰레드가 1초마다 번갈아 "hello child" / "hello parent" 출력
 *   - 이진 플래그(turn) 1개 : 0 = 부모 차례, 1 = 자식 차례
 *   - 상호 배제는 뮤텍스, 순서 동기화는 조건변수
 *
 * 사용법: ./t3_pingpong [반복횟수=5]
 * 컴파일: gcc -Wall -O2 -o t3_pingpong t3_pingpong.c -lpthread
 */
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <unistd.h>

#define PARENT 0
#define CHILD  1

static int turn = PARENT;                                  /* 이진 플래그: 지금 누구 차례인가 */
static pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;  /* turn 을 보호 */
static pthread_cond_t  cond  = PTHREAD_COND_INITIALIZER;   /* turn 이 바뀌었음을 알림 */
static int rounds = 5;

/* 내 차례가 올 때까지 기다린 뒤, 1초 쉬고, 메시지를 출력하고, 차례를 넘긴다 */
static void take_turn(int me, const char *msg)
{
    pthread_mutex_lock(&mutex);
    while (turn != me)                          /* 내 차례가 아니면 잠든다 (while 로 재확인) */
        pthread_cond_wait(&cond, &mutex);
    pthread_mutex_unlock(&mutex);               /* 쉬는 동안엔 잠금을 들고 있지 않는다 */

    sleep(1);                                   /* 1초 간격 만들기 */

    pthread_mutex_lock(&mutex);
    printf("%s\n", msg);
    fflush(stdout);
    turn = (me == PARENT) ? CHILD : PARENT;     /* 플래그를 상대 차례로 뒤집기 */
    pthread_cond_signal(&cond);                 /* 기다리는 상대를 깨움 */
    pthread_mutex_unlock(&mutex);
}

static void *child_thread(void *arg)
{
    (void)arg;
    for (int i = 0; i < rounds; i++)
        take_turn(CHILD, "  hello parent   (자식 쓰레드)");
    return NULL;
}

int main(int argc, char *argv[])
{
    if (argc > 1) rounds = atoi(argv[1]);

    pthread_t tid;
    pthread_create(&tid, NULL, child_thread, NULL);

    for (int i = 0; i < rounds; i++)            /* main 쓰레드가 "부모" 역할 */
        take_turn(PARENT, "hello child    (부모 쓰레드)");

    pthread_join(tid, NULL);
    pthread_mutex_destroy(&mutex);
    pthread_cond_destroy(&cond);
    return 0;
}
