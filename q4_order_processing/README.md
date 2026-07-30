# Q4: Multithreaded Order Processing System

Simulates a food delivery platform's kitchen and delivery pipeline: a kitchen (producer) thread prepares orders into a fixed-size shared queue, a delivery (consumer) thread drains it, and a monitoring thread reports the system's state every 5 seconds. Built entirely on POSIX threads, a mutex, and condition variables - no busy-waiting anywhere.

## Build and run

```bash
gcc -Wall -Wextra -o order_system order_system.c -lpthread
./order_system
```

The program processes a fixed `TOTAL_ORDERS = 20` orders and then exits (rather than running forever), so a run is reproducible and finite for grading; a full run takes about 80 seconds because delivery (4s/order) is slower than kitchen prep (2s/order), and 20 orders have to clear the slower stage. Captured output from an actual run is in `outputs/sample_run.txt`.

## Shared state and protection

Everything the three threads touch together lives in one `order_queue_t` struct: a `QUEUE_CAPACITY = 5` circular buffer (`orders`, `head`, `tail`, `count`), the running totals `orders_prepared` / `orders_delivered`, and two coordination flags (`producer_done`, `shutdown`). It is guarded by a single `pthread_mutex_t lock` - every read or write of any of those fields, from any thread, happens between a `pthread_mutex_lock`/`pthread_mutex_unlock` pair. There's no field that's "mostly safe to read without the lock"; the monitoring thread takes the same mutex as the kitchen and delivery threads even though it only reads.

Two condition variables implement the bounded-buffer handoff:

- `not_full`: the kitchen thread waits on this when `count == QUEUE_CAPACITY`; the delivery thread signals it after removing an order (there is now space).
- `not_empty`: the delivery thread waits on this when `count == 0`; the kitchen thread signals it after adding an order (there is now work).

A third, `monitor_wake`, is used only to let the monitoring thread's own wait be interrupted early at shutdown (see below).

## Producer, consumer, and the full/empty conditions

Kitchen thread (`kitchen_thread`): prepares each order (`sleep(2)`, representing 2 seconds of kitchen work happening *outside* the lock, so it never blocks the other threads while "cooking"), then takes the lock and loops `while (q->count == QUEUE_CAPACITY) pthread_cond_wait(&q->not_full, &q->lock)` before writing into the buffer. `pthread_cond_wait` releases the lock while waiting and reacquires it before returning, so the queue is never observed in an inconsistent state by another thread while the kitchen is asleep on `not_full`. The `while` (not `if`) guards against spurious wakeups, per standard condition-variable usage.

Delivery thread (`delivery_thread`): the mirror image - waits on `not_empty` while `count == 0 && !producer_done`, removes one order, signals `not_full`, *then* unlocks and sleeps 4 seconds for the actual delivery outside the lock, and only takes the lock again afterward to increment `orders_delivered`. Removing the order from the queue before the 4-second delivery sleep - rather than after - is what lets the kitchen keep filling the freed slot while a delivery is still in progress.

Termination is a flag, not a sentinel value: once the kitchen has produced all `TOTAL_ORDERS`, it sets `producer_done = 1` and broadcasts `not_empty` so a delivery thread stuck waiting on an empty queue re-checks and notices there's nothing left to *ever* arrive. The delivery thread's loop condition (`count == 0 && producer_done` → break) is what lets it drain every remaining queued order before exiting rather than stopping the instant the flag flips.

## Monitoring thread

`monitor_thread` reports `Orders prepared`, `Orders delivered`, and `Current Queue size` by reading the shared struct under the same `lock` used by the other two threads - there's no separate, weaker synchronization path for "just reading". Rather than a plain `sleep(5)` - which would leave the thread sleeping for up to 5 extra seconds after the real work is already done - it uses `pthread_cond_timedwait(&q->monitor_wake, &q->lock, &deadline)` with a 5-second deadline: this behaves like a `sleep()` on every normal tick (the wait simply times out and the loop prints a report), but `main` can also `pthread_cond_signal(&q->monitor_wake)` once the kitchen and delivery threads have both finished, waking the monitor immediately instead of it lingering.

## Shutdown sequence

`main` joins `kitchen` then `delivery` (in that order - delivery can't finish before kitchen stops producing, so joining kitchen first is a wait that would happen anyway), then takes the lock once more to set `shutdown = 1` and signal `monitor_wake`, and finally joins the monitor. All three threads are always given the chance to reach a natural return from their thread function; none are cancelled or killed. Every mutex and condition variable is destroyed in `order_queue_destroy` right before `main` returns.

## Sample output

From `outputs/sample_run.txt` - the queue climbing to and holding at its capacity of 5 (because delivery is the slower stage) is visible almost immediately, and every monitoring report matches the surrounding `[kitchen]`/`[delivery]` lines exactly:

```
[kitchen] prepared order 10 (queue size 5)
[delivery] delivered order 5 (total delivered 5)
[delivery] picked up order 6 (queue size 4)
[kitchen] prepared order 11 (queue size 5)
---
Orders prepared: 11
Orders delivered: 5
Current Queue size: 5
---
```

and the final lines showing every order drained and a clean exit:

```
[delivery] delivered order 20 (total delivered 20)
---
Orders prepared: 20
Orders delivered: 20
Current Queue size: 0
---
All 20 orders prepared and delivered.
```

At no point in the full transcript does `Current Queue size` exceed `5` or go negative, and every `delivered` count is always less than or equal to the corresponding `prepared` count at the same instant - the two invariants the mutex and condition variables exist to guarantee.
