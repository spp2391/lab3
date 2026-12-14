/* t1_thread_basics.c
 * 실습 5-2: 쓰레드 관련 함수 익히기
 *   (1) pthread_create / pthread_join : 쓰레드 생성, 인자 전달, 반환값 받기
 *   (2) 경쟁 상태(race condition) : 보호 없이 공유변수를 증가시키면 결과가 틀린다
 *   (3) 뮤텍스(mutex) 로 해결
 *   (4) 원자형 변수(atomic) 로 해결
 *
 * 컴파일: gcc -Wall -O2 -o t1_thread_basics t1_thread_basics.c -lpthread
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>

#define NUM_THREADS 10
#define INCREMENTS_PER_THREAD 1000000   /* 기대값: 10 * 1,000,000 = 10,000,000 */

/* ---------------------------------------------------------------
 * (1) 쓰레드 생성 / 인자 전달 / 반환값
 * --------------------------------------------------------------- */
void *hello_thread(void *arg)
{
    int id = *(int *)arg;               /* void* 를 int* 로 되돌려 값을 꺼낸다 */
    printf("  [쓰레드 %d] Hello, World!\n", id);
    return (void *)(intptr_t)(id * 10); /* 종료값: join 하는 쪽이 받는다 */
}

void demo_create_join(void)
{
    pthread_t tid[3];
    int ids[3];                          /* 쓰레드마다 "자기만의" 인자 칸을 준다 */
    printf("== (1) 쓰레드 생성/결합 ==\n");

    for (int i = 0; i < 3; i++) {
        ids[i] = i;                      /* 주의: &i 를 넘기면 i 가 바뀌어 버린다 */
        int st = pthread_create(&tid[i], NULL, hello_thread, &ids[i]);
        if (st != 0) { fprintf(stderr, "pthread_create 실패: %d\n", st); exit(1); }
    }
    for (int i = 0; i < 3; i++) {
        void *ret;
        pthread_join(tid[i], &ret);      /* 쓰레드가 끝날 때까지 기다리고 반환값 회수 */
        printf("  join: 쓰레드 %d 의 반환값 = %ld\n", i, (long)(intptr_t)ret);
    }
}

/* ---------------------------------------------------------------
 * (2) 경쟁 상태 : 보호 없는 카운터
 * --------------------------------------------------------------- */
/* volatile: 컴파일러가 최적화로 레지스터에서만 계산해 버리면 경쟁이 안 보이므로,
 * 매번 메모리를 읽고 쓰도록 강제한다. (그래도 보호가 아니라 '관찰용') */
static volatile int counter_unsafe = 0;

void *worker_unsafe(void *arg)
{
    (void)arg;
    for (int i = 0; i < INCREMENTS_PER_THREAD; i++)
        counter_unsafe += 1;     /* load → add → store 3단계라 끼어들기가 가능 */
    return NULL;
}

/* ---------------------------------------------------------------
 * (3) 뮤텍스 : 임계 구역(critical section) 을 한 번에 한 쓰레드만
 * --------------------------------------------------------------- */
static int counter_mutex = 0;
static pthread_mutex_t mtx = PTHREAD_MUTEX_INITIALIZER;

void *worker_mutex(void *arg)
{
    (void)arg;
    for (int i = 0; i < INCREMENTS_PER_THREAD; i++) {
        pthread_mutex_lock(&mtx);
        counter_mutex += 1;
        pthread_mutex_unlock(&mtx);
    }
    return NULL;
}

/* ---------------------------------------------------------------
 * (4) 원자형 변수 : 잠금 없이 한 번에(atomic) 증가
 * --------------------------------------------------------------- */
static atomic_int counter_atomic = 0;

void *worker_atomic(void *arg)
{
    (void)arg;
    for (int i = 0; i < INCREMENTS_PER_THREAD; i++)
        atomic_fetch_add(&counter_atomic, 1);
    return NULL;
}

/* 같은 모양의 실험을 세 번 하기 위한 도우미: NUM_THREADS 개를 만들어 모두 join */
double run(void *(*fn)(void *))
{
    pthread_t tid[NUM_THREADS];
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < NUM_THREADS; i++) pthread_create(&tid[i], NULL, fn, NULL);
    for (int i = 0; i < NUM_THREADS; i++) pthread_join(tid[i], NULL);
    clock_gettime(CLOCK_MONOTONIC, &b);
    return (b.tv_sec - a.tv_sec) + (b.tv_nsec - a.tv_nsec) / 1e9;
}

int main(void)
{
    demo_create_join();

    printf("\n== (2)~(4) 공유 카운터: %d 개 쓰레드 x %d 번 증가 (정답 %d) ==\n",
           NUM_THREADS, INCREMENTS_PER_THREAD, NUM_THREADS * INCREMENTS_PER_THREAD);

    double t1 = run(worker_unsafe);
    printf("  보호 없음 : %8d  (%.3f초)  <- 실행할 때마다 달라지고 보통 틀림\n", counter_unsafe, t1);

    double t2 = run(worker_mutex);
    printf("  뮤텍스    : %8d  (%.3f초)  <- 정확하지만 lock/unlock 비용\n", counter_mutex, t2);

    double t3 = run(worker_atomic);
    printf("  원자 변수 : %8d  (%.3f초)  <- 정확하고 대체로 더 빠름\n", atomic_load(&counter_atomic), t3);

    pthread_mutex_destroy(&mtx);
    return 0;
}
