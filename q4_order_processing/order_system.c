#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <time.h>
#include <pthread.h>

#define QUEUE_CAPACITY 5
#define TOTAL_ORDERS 20
#define PREP_SECONDS 2
#define DELIVERY_SECONDS 4
#define MONITOR_INTERVAL_SECONDS 5

typedef struct {
    int orders[QUEUE_CAPACITY];
    int head;
    int tail;
    int count;
    int orders_prepared;
    int orders_delivered;
    int producer_done;
    int shutdown;

    pthread_mutex_t lock;
    pthread_cond_t not_full;
    pthread_cond_t not_empty;
    pthread_cond_t monitor_wake;
} order_queue_t;

static void order_queue_init(order_queue_t *q) {
    q->head = 0;
    q->tail = 0;
    q->count = 0;
    q->orders_prepared = 0;
    q->orders_delivered = 0;
    q->producer_done = 0;
    q->shutdown = 0;
    pthread_mutex_init(&q->lock, NULL);
    pthread_cond_init(&q->not_full, NULL);
    pthread_cond_init(&q->not_empty, NULL);
    pthread_cond_init(&q->monitor_wake, NULL);
}

static void order_queue_destroy(order_queue_t *q) {
    pthread_mutex_destroy(&q->lock);
    pthread_cond_destroy(&q->not_full);
    pthread_cond_destroy(&q->not_empty);
    pthread_cond_destroy(&q->monitor_wake);
}

static void* kitchen_thread(void *arg) {
    order_queue_t *q = arg;

    for (int order_id = 1; order_id <= TOTAL_ORDERS; order_id++) {
        sleep(PREP_SECONDS);

        pthread_mutex_lock(&q->lock);
        while (q->count == QUEUE_CAPACITY) {
            pthread_cond_wait(&q->not_full, &q->lock);
        }
        q->orders[q->tail] = order_id;
        q->tail = (q->tail + 1) % QUEUE_CAPACITY;
        q->count++;
        q->orders_prepared++;
        printf("[kitchen] prepared order %d (queue size %d)\n", order_id, q->count);
        pthread_cond_signal(&q->not_empty);
        pthread_mutex_unlock(&q->lock);
    }

    pthread_mutex_lock(&q->lock);
    q->producer_done = 1;
    pthread_cond_broadcast(&q->not_empty);
    pthread_mutex_unlock(&q->lock);
    return NULL;
}

static void* delivery_thread(void *arg) {
    order_queue_t *q = arg;

    while (1) {
        pthread_mutex_lock(&q->lock);
        while (q->count == 0 && !q->producer_done) {
            pthread_cond_wait(&q->not_empty, &q->lock);
        }
        if (q->count == 0 && q->producer_done) {
            pthread_mutex_unlock(&q->lock);
            break;
        }
        int order_id = q->orders[q->head];
        q->head = (q->head + 1) % QUEUE_CAPACITY;
        q->count--;
        printf("[delivery] picked up order %d (queue size %d)\n", order_id, q->count);
        pthread_cond_signal(&q->not_full);
        pthread_mutex_unlock(&q->lock);

        sleep(DELIVERY_SECONDS);

        pthread_mutex_lock(&q->lock);
        q->orders_delivered++;
        printf("[delivery] delivered order %d (total delivered %d)\n", order_id, q->orders_delivered);
        pthread_mutex_unlock(&q->lock);
    }
    return NULL;
}

static void* monitor_thread(void *arg) {
    order_queue_t *q = arg;

    pthread_mutex_lock(&q->lock);
    while (!q->shutdown) {
        struct timespec deadline;
        clock_gettime(CLOCK_REALTIME, &deadline);
        deadline.tv_sec += MONITOR_INTERVAL_SECONDS;

        /* Times out every 5 seconds to print a report, or wakes early once
           main signals shutdown so the thread doesn't linger after the
           kitchen and delivery threads have already finished. */
        pthread_cond_timedwait(&q->monitor_wake, &q->lock, &deadline);
        printf("---\nOrders prepared: %d\nOrders delivered: %d\nCurrent Queue size: %d\n---\n",
               q->orders_prepared, q->orders_delivered, q->count);
    }
    pthread_mutex_unlock(&q->lock);
    return NULL;
}

int main(void) {
    order_queue_t queue;
    order_queue_init(&queue);

    pthread_t kitchen, delivery, monitor;
    pthread_create(&kitchen, NULL, kitchen_thread, &queue);
    pthread_create(&delivery, NULL, delivery_thread, &queue);
    pthread_create(&monitor, NULL, monitor_thread, &queue);

    pthread_join(kitchen, NULL);
    pthread_join(delivery, NULL);

    pthread_mutex_lock(&queue.lock);
    queue.shutdown = 1;
    pthread_cond_signal(&queue.monitor_wake);
    pthread_mutex_unlock(&queue.lock);
    pthread_join(monitor, NULL);

    printf("All %d orders prepared and delivered.\n", TOTAL_ORDERS);
    order_queue_destroy(&queue);
    return 0;
}
