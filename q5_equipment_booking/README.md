# Q5: Concurrent TCP Equipment Booking System

A university lab equipment booking system: a multithreaded TCP server authenticates users against a registered list, lets an authenticated client view equipment and reserve one item, and prevents two users from reserving the same item at once. One thread per connected client, one shared mutex-protected equipment table, one line-based text protocol.

## Build and run

```bash
gcc -Wall -Wextra -o server server.c -lpthread
gcc -Wall -Wextra -o client client.c

./server            # in one terminal
./client            # in another, once per user
```

`users.txt` (next to the server binary, not compiled into it) holds the registered accounts as plain `id:password` lines. The server loads it once at startup; edit it and restart to add or remove users.

## Communication protocol

A small newline-terminated text protocol over one TCP connection per client:

```
client -> server   AUTH <user_id> <password>
server -> client    AUTH_OK               (or AUTH_FAIL)

server -> client    EQUIPMENT_LIST
                    1) Oscilloscope [available]
                    2) 3D Printer [reserved]
                    ...
                    END

client -> server    RESERVE <item_number>
server -> client    RESERVED <name>       (or DENIED <name> is already reserved by <user>)
                                          (or INVALID selection out of range)

client -> server    QUIT
```

Both sides read with `read_line()`, a byte-at-a-time reader that stops at `\n` and strips a trailing `\r`. This is necessary because TCP is a byte stream, not a message stream: a single `recv()` is not guaranteed to return exactly one line's worth of bytes, and assuming otherwise (as a naive "one `recv()` = one message" implementation would) breaks the moment a message straddles two TCP segments.

## Authentication

Per the assignment scope, this is authentication only, no password changes, no roles, no encryption: `load_registered_users()` parses `users.txt` into an in-memory array once at startup, and `authenticate(id, password)` does a linear `strcmp` scan against it. A client's very first line must be `AUTH <id> <password>`; anything else, or a non-matching pair, gets `AUTH_FAIL` and the connection is closed immediately without ever sending the equipment list. That ordering is what satisfies "prevent unauthorized users from accessing equipment information" - the equipment list and the `RESERVE` command are simply unreachable code paths until `authenticate()` has returned true for that connection.

## Concurrency and shared resource protection

Every accepted connection gets its own `client_thread` via `pthread_create` (`pthread_detach` immediately after, since the server never needs to join a client thread - it just outlives them). Two pieces of shared state, guarded by two separate mutexes:

- `equipment[]` (name + `reserved_by`), under `equipment_lock`. `handle_reserve()` holds this lock for the entire check-then-set sequence - check if `reserved_by` is empty, and if so set it - so two clients requesting the same item at the same instant are serialized: whichever thread reaches the lock first reserves it, and the second sees `reserved_by` already set and gets `DENIED`. There is no window where both could read "available" before either writes.
- `connected_users[]`, under `clients_lock`, updated on successful auth and on disconnect, purely for the server's own console display.

A third mutex, `log_lock`, exists only to keep the console readable: a single `printf()` call is atomic against other threads, but `print_status()` makes several calls in a row to lay out one status block, and without `log_lock` two threads' blocks could interleave line by line on the terminal. This was an actual bug caught while testing five simultaneous clients (see below) and fixed by wrapping the whole block in one lock/unlock pair.

`signal(SIGPIPE, SIG_IGN)` in `main()` is what keeps an unexpected client disconnect from taking the whole server down: writing to a socket the peer already closed raises `SIGPIPE`, whose default action terminates the process. Beyond that, `read_line()` and every `recv()`/`send()` call is checked for a `<= 0` return, and a client's thread simply cleans up (`remove_connected_user`, `close(fd)`) and returns on any error or disconnect rather than assuming the connection is still good.

## Client session

`client.c` connects, prompts for a user ID and password, sends `AUTH`, and prints the result. On success it prints the equipment list, prompts once for a selection (`0` to skip, matching "allow the user to request one item"), sends `RESERVE` or `QUIT`, prints the server's response, then always ends with `Session closed. Goodbye, <user_id>` before closing its socket - the server's own command loop can handle more than one `RESERVE` per connection (a more capable client could reserve several times in one session), but the reference client here does exactly the one reservation the assignment describes.

## Demonstration output

All captured in `outputs/`, from an actual run of the built binaries:

- `client_alice_reserve.txt` / `client_carol_reserve.txt`: successful authentication, equipment list, successful reservation, graceful goodbye.
- `client_bob_bad_password.txt`: wrong password, `AUTH_FAIL`, no equipment list ever sent.
- `client_bob_conflict.txt`: bob authenticates correctly, then tries to reserve alice's already-reserved Oscilloscope and is denied by name and owner.
- `concurrent_{dave,erin,alice,bob,carol}.txt`: **five clients launched at the same instant**, all requesting item 4 (the Spectrometer). Exactly one (`dave`, in this run) got `Reservation successful`; the other four all got `Reservation denied: Spectrometer is already reserved by dave` - the mutex serialized the race with no double-booking and no crash.
- `client_abrupt_disconnect.txt`: a client given no input at all exits cleanly with "No input received, closing connection." rather than sending garbage.
- `client_after_disconnects.txt`: a normal client session succeeds immediately after the abrupt-disconnect cases, showing the server kept running.
- `server_log.txt`: the full server-side console transcript for the entire run above - every authentication attempt, every reservation decision, and a status block (connected users + equipment table) after each state change, with no interleaved/garbled lines between the concurrent clients.

Excerpt from `server_log.txt` for the five-way race on the Spectrometer:

```
[server] dave reserved 'Spectrometer'
[server] --- status ---
[server] connected users (2): dave, erin
[server] equipment:
[server]   1) Oscilloscope         reserved by alice
[server]   2) 3D Printer           reserved by carol
[server]   3) Soldering Station    available
[server]   4) Spectrometer         reserved by dave
[server]   5) VR Headset           available
[server] --------------
```

followed by `erin's request for 'Spectrometer' was denied`, `alice's request for 'Spectrometer' was denied`, `bob's request for 'Spectrometer' was denied`, and `carol's request for 'Spectrometer' was denied` - each logged individually as its own thread reached the lock and lost the race.

## Bugs found and fixed while testing

Building this by writing the code first and then actually running five concurrent clients against it (rather than reasoning about it in the abstract) surfaced three real issues, all fixed in the committed source:

1. `remove_connected_user` originally tried to assign one C array to another (`connected_users[i] = connected_users[...]`), which doesn't compile - fixed to a `strcpy` + swap-remove.
2. The server's console output never appeared while running, because stdout is fully buffered (not line-buffered) once it's redirected to a file - fixed with `setvbuf(stdout, NULL, _IOLBF, 0)` so every status line reaches the log immediately, which matters for a server whose whole point is live monitoring.
3. Under concurrent load, `print_status()`'s several separate `printf` calls interleaved across threads into garbled console output - fixed with the dedicated `log_lock` described above.
4. A client given no stdin input at all (simulating a client that disconnects before authenticating) sent uninitialized stack memory as the user ID - fixed by checking `fgets()`'s return value before using the buffer.
