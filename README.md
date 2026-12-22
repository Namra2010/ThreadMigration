# PSU Thread Migration

A POSIX-thread migration project for Linux hosts. It uses sockets to transfer
thread execution state, `ucontext_t` to represent the execution context, and
pthread stack configuration to continue execution on a destination host.

The project progresses through five applications:

| Application | Purpose | Status |
| --- | --- | --- |
| `app1.c` | Basic migration from one host to another | Implemented |
| `app2.c` | Migration of stack memory and stack-relative register values | Implemented |
| `app3.c` | Clean termination after migration | Implemented |
| `app4.c` | Migration across multiple hosts | Implemented |
| `app5.c` | Bidirectional application messages after migration | In progress |

## How It Works

Each application uses the API declared in `psu_thread.h`.

1. `psu_thread_setup_init(mode)` initializes the migration mode. Mode `0`
   creates a source thread. A value greater than `0` makes the process wait
   for an incoming migration.
2. `psu_thread_create()` creates either a normal pthread or a receiver pthread
   whose stack is populated with migrated thread state.
3. `psu_thread_migrate(hostname)` captures the current context, retrieves the
   pthread stack address and size, and sends the context metadata and stack
   contents over TCP.
4. On the destination, the implementation copies the stack onto a heap-backed
   region, relocates stack pointers and register values, configures the new
   pthread stack, and switches into the saved context.

The migration protocol uses port `8080` for thread transfer. App 5 also defines
its own application-message port (`20022`) for communication after migration.

## Build

The Makefile builds all applications with GCC:

```sh
make
```

This produces:

```text
app1
app2
app3
app4
app5
```

To build binaries containing GDB symbols:

```sh
make debug
```

To remove the built binaries:

```sh
make clean
```

The project requires Linux, pthread support, and a compiler/runtime that
provides `ucontext_t`.

## Running the Applications

Run a destination process before a source process. The second argument to every
application is the migration mode:

- `0`: source process
- any positive integer: destination/listener process

The source process receives the destination hostname as the first argument.

### App 1

```sh
# Destination
./app1 unused-hostname 1

# Source
./app1 destination-hostname 0
```

App 1 verifies that the thread can resume on another host and continue after
the migration call.

### App 2

```sh
# Destination
./app2 unused-hostname 1

# Source
./app2 destination-hostname 0
```

App 2 verifies that stack memory and local state survive the migration.

### App 3

```sh
# Destination
./app3 unused-hostname 1

# Source
./app3 destination-hostname 0
```

App 3 exercises nested function calls and controlled thread exit after the
migrated context finishes.

### App 4

App 4 supports one or two destination hostnames:

```sh
# Destination on host 2
./app4 host1 host2 1

# Destination on host 3
./app4 host1 host2 1

# Source
./app4 host2 host3 0
```

The source migrates to the first hostname, then the migrated thread migrates
again to the second hostname.

With only two arguments, the second hostname defaults to the first:

```sh
./app4 destination-hostname 0
```

### App 5

App 5 is an experimental bidirectional communication example. It uses a three
party setup and connects migrated child threads to application-level TCP
servers:

```sh
./app5 host1 host2 1
./app5 host1 host2 0
```

The exact deployment role depends on the machine's mode and the hostnames
provided.

## Implementation Details

### Stack State

The migrated metadata contains:

- `ucontext_t ctx`
- the source stack base address
- the source stack size

The receiver allocates a destination stack and copies the complete source stack
byte-for-byte. Before execution resumes, the implementation:

- calculates the destination/source stack offset;
- adjusts register values that point inside the source stack;
- scans copied stack words and relocates source-stack pointers;
- updates floating-point context references;
- installs padding around the migrated stack region.

### Padding

`pthread_attr_setstack()` lets a destination pthread use the migrated heap
region as its stack. Padding is added around that region because pthread runtime
activity may otherwise overwrite migrated stack contents near the active end of
the stack.

### Clean Exit

Normal pthread unwinding may follow stack frames that refer to source-host
addresses and therefore fail after migration. The thread wrapper retains a
saved return context and uses `setcontext()` or `swapcontext()` to restore it
before allowing an invalid reconstructed stack to enter the normal exit path.

## Major Challenges

- distinguishing CPU-context migration from complete stack migration;
- relocating `RSP`, `RBP`, and other address-valued registers;
- identifying and rewriting pointers stored inside copied stack memory;
- preventing destination pthread runtime activity from overwriting migrated
  stack contents;
- avoiding source-stack unwinding during `pthread_exit()` or thread return;
- resetting migration state correctly for repeated migrations;
- evolving the original one-transfer socket protocol for App 5's message traffic.

Debugging evidence is preserved in
[`debug_logs.md`](/Users/namragandhi/Downloads/ThreadMigration/debug_logs.md).

## Project Status

Apps 1-4 demonstrate the core progression:

- App 1 establishes instruction/context migration.
- App 2 adds complete stack transfer and address relocation.
- App 3 adds a controlled exit path.
- App 4 verifies migration through more than one destination.

App 5 is not fully complete. Its communication design requires a lock synchronization system in place to prevent race conditions and allow machines to migrate the threads successfully without conflict.

## Repository Layout

```text
app1.c          Basic migration application
app2.c          Stack-migration application
app3.c          Nested calls and clean exit
app4.c          Multiple-migration application
app5.c          Bidirectional communication experiment
psu_thread.h    Migration API and implementation
Makefile        Build and cleanup targets
debug_logs.md   GDB output and debugging notes
output_app*/    Captured output by application and device
```

## References

- Linux `pthread_attr_setstack()`:
  <https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/p/pthread_attr_setstack.html>
- Linux `ucontext_t` and context switching:
  <https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/u/ucontext_t.html>
- GCC return-address built-ins:
  <https://gcc.gnu.org/onlinedocs/gcc/Return-Address.html>
- POSIX socket `send()` documentation:
  <https://www.linuxhowtos.org/manpages/2/send.htm>
