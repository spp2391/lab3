/* t2_bounded_buffer.c
 * 실습 5-3: 쓰레드를 이용한 생산자-소비자 문제 (제한 버퍼, Bounded Buffer)
 *   - 생산자/소비자 쓰레드를 각각 2개 이상 만들 수 있다.
 *   - 뮤텍스 1개 + 조건변수 2개(not_full, not_empty) 사용
 *
 * 사용법: ./t2_bounded_buffer [생산자수=3] [소비자수=2] [생산자당_아이템수=8]
 * 컴파일: gcc -Wall -O2 -o t2_bounded_buffer t2_bounded_buffer.c -lpthread
 */
#include <stdio.h>
#include <stdlib.h>
#include <pthread.h>
#include <unistd.h>

#define BUFFER_SIZE 5            /* 일부러 작게 -> 가득 참/비어 있음 상황을 쉽게 관찰 */

typedef struct {
    int item[BUFFER_SIZE];       /* 원형 큐(circular buffer) */
    int in, out;                 /* in: 다음에 넣을 위치, out: 다음에 꺼낼 위치 */
    int count;                   /* 현재 들어있는 개수 */
    int done;                    /* 모든 생산자가 끝났으면 1 */
    pthread_mutex_t mutex;       /* 버퍼 전체를 보호 */
    pthread_cond_t  not_full;    /* "자리가 생겼다" -> 대기 중인 생산자를 깨움 */
    pthread_cond_t  not_empty;   /* "물건이 생겼다" -> 대기 중인 소비자를 깨움 */
} buffer_t;

static buffer_t bb = {
    .in = 0, .out = 0, .count = 0, .done = 0,
    .mutex     = PTHREAD_MUTEX_INITIALIZER,
    .not_full  = PTHREAD_COND_INITIALIZER,
    .not_empty = PTHREAD_COND_INITIALIZER,
};

static int items_per_producer = 8;

/* ---- 버퍼에 넣기 ---- */
void insert_item(int id, int item)
{
    pthread_mutex_lock(&bb.mutex);

    /* [중요] if 가 아니라 while : 깨어났을 때 조건을 "다시" 확인해야 안전하다
     * (여러 쓰레드가 동시에 깨어나거나, 이유 없이 깨어나는 spurious wakeup 대비) */
    while (bb.count == BUFFER_SIZE)
        pthread_cond_wait(&bb.not_full, &bb.mutex);   /* 뮤텍스를 풀고 잠듦 -> 깨면 다시 잠금 */

    bb.item[bb.in] = item;
    bb.in = (bb.in + 1) % BUFFER_SIZE;
    bb.count++;
    printf("[생산자 %d] 생산 item=%3d   (버퍼 %d/%d)\n", id, item, bb.count, BUFFER_SIZE);

    pthread_cond_signal(&bb.not_empty);               /* 소비자 한 명 깨우기 */
    pthread_mutex_unlock(&bb.mutex);
}

/* ---- 버퍼에서 꺼내기. 꺼낼 것이 없고 생산이 끝났으면 0 반환 ---- */
int remove_item(int id, int *item)
{
    pthread_mutex_lock(&bb.mutex);

    while (bb.count == 0 && !bb.done)
        pthread_cond_wait(&bb.not_empty, &bb.mutex);

    if (bb.count == 0 && bb.done) {                   /* 더 올 물건이 없다 -> 종료 */
        pthread_mutex_unlock(&bb.mutex);
        return 0;
    }

    *item = bb.item[bb.out];
    bb.out = (bb.out + 1) % BUFFER_SIZE;
    bb.count--;
    printf("            [소비자 %d] 소비 item=%3d   (버퍼 %d/%d)\n", id, *item, bb.count, BUFFER_SIZE);

    pthread_cond_signal(&bb.not_full);                /* 생산자 한 명 깨우기 */
    pthread_mutex_unlock(&bb.mutex);
    return 1;
}

void *producer(void *arg)
{
    int id = (int)(long)arg;
    for (int i = 0; i < items_per_producer; i++) {
        int item = id * 100 + i;                      /* 누가 만든 것인지 알 수 있게 */
        usleep(rand() % 200000);                      /* 생산에 걸리는 시간(0~0.2초) */
        insert_item(id, item);
    }
    return NULL;
}

void *consumer(void *arg)
{
    int id = (int)(long)arg, item;
    while (remove_item(id, &item))
        usleep(rand() % 400000);                      /* 소비에 걸리는 시간(0~0.4초) -> 소비자가 느리면 버퍼가 참 */
    printf("            [소비자 %d] 종료\n", id);
    return NULL;
}

int main(int argc, char *argv[])
{
    int np = argc > 1 ? atoi(argv[1]) : 3;
    int nc = argc > 2 ? atoi(argv[2]) : 2;
    if (argc > 3) items_per_producer = atoi(argv[3]);
    if (np < 1 || nc < 1 || np > 64 || nc > 64) { fprintf(stderr, "개수는 1~64\n"); return 1; }

    pthread_t ptid[64], ctid[64];
    srand(1234);
    printf("생산자 %d, 소비자 %d, 생산자당 %d개 (총 %d개)\n\n", np, nc, items_per_producer, np * items_per_producer);

    for (long i = 0; i < nc; i++) pthread_create(&ctid[i], NULL, consumer, (void *)(i + 1));
    for (long i = 0; i < np; i++) pthread_create(&ptid[i], NULL, producer, (void *)(i + 1));

    for (int i = 0; i < np; i++) pthread_join(ptid[i], NULL);   /* 생산자들이 모두 끝나길 기다림 */

    pthread_mutex_lock(&bb.mutex);
    bb.done = 1;                                                /* "더 이상 생산 없음" 표시 */
    pthread_cond_broadcast(&bb.not_empty);                      /* 잠든 소비자 전원 깨우기(종료 판단하도록) */
    pthread_mutex_unlock(&bb.mutex);

    for (int i = 0; i < nc; i++) pthread_join(ctid[i], NULL);

    printf("\n완료: 남은 아이템 = %d (0 이어야 정상)\n", bb.count);
    return 0;
}
