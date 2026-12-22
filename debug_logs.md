# PSU Thread Migration -- Debug Logs

This document contains the main debugging output collected during
development of the PSU thread migration implementation. The logs are
kept separately from the main report so that the report can focus on the
progression, challenges, and solutions.

## 1. Early App1 Failure -- Invalid Instruction Pointer

``` text
Thread 2 "app1" received signal SIGSEGV, Segmentation fault.
0x00007fbcb21de1ca in ?? ()
(gdb) p/x $pc
$1 = 0x7fbcb21de1ca
(gdb) p/x $_siginfo._sifields._sigfault.si_addr
$2 = 0x7fbcb21de1ca
(gdb) x/gx $rsp-8
0x7ffff77c4f08: 0x00007fbcb21de1ca
(gdb) bt
#0 0x00007fbcb21de1ca in ?? ()
#1 0x0000000000000000 in ?? ()
```

This was one of the early indications that the destination execution
address was not being restored correctly.

## 2. Stack Migration -- Register Relocation

``` text
sizeof(migrated_thread) = 984
received metadata bytes = 984
Received stack_addr = 0x7f01d1088000
Received stack_size = 8388608
Received RSP = 0x7f01d1886a80
Received RBP = 0x7f01d1886ed0
Received RIP = 0x401412
New Stack Address = 0x7f4b9a4f5010
received stack bytes = 8388608
Migrate Flag = 1
RSP Offset = 0x7fea80
RSP Offset = 0x7feed0
Current RIP = 0x400f24
New RIP = 0x401412
New RSP = 0x7f4b9acf3a90
New RBP = 0x7f4b9acf3ee0
Hostname: e5-cse-135-07.cse.psu.edu
Foo: Exit
Segmentation fault
```

The migrated function reached its expected output, showing that the
basic stack/register relocation was working, but the process still
failed afterward.

## 3. Stale Source-Stack Pointers

``` text
sizeof(migrated_thread) = 984
received metadata bytes = 984
Received stack_addr = 0x7f8e0f5c2000
Received stack_size = 8388608
Received RSP = 0x7f8e0fdc0a80
Received RBP = 0x7f8e0fdc0ed0
Received RIP = 0x401412
New Stack Address = 0x7ffff6fd6010
received stack bytes = 8388608
Migrate Flag = 1
RSP Offset = 0x7fea80
RSP Offset = 0x7feed0
Current RIP = 0x400f24
New RIP = 0x401412
New RSP = 0x7ffff77d4a90
New RBP = 0x7ffff77d4ee0
Hostname: e5-cse-135-07.cse.psu.edu
Foo: Exit
```

Followed by:

``` text
Thread 2 "app1" received signal SIGSEGV, Segmentation fault.
foo (arg=<error reading variable: Cannot access memory at address 0x7f8e0fdc0ee8>) at app1.c:35
Backtrace stopped: Cannot access memory at address 0x7f8e0fdc0ef8
```

The source-stack addresses in the error were a key clue that some
pointers stored inside the copied stack still referred to the old source
stack.

## 4. Stack Padding / Destination Runtime Interaction

An experiment without sufficient stack padding resulted in a crash
during hostname resolution:

``` text
Thread 2 "app1" received signal SIGSEGV, Segmentation fault.
0x00007ffff79385c2 in __nss_hostname_digits_dots_context () from /lib64/libc.so.6

(gdb) bt
#0 0x00007ffff79385c2 in __nss_hostname_digits_dots_context () from /lib64/libc.so.6
#1 0x00007ffff79267cd in gethostbyname () from /lib64/libc.so.6
#2 0x00000000004017c5 in psu_thread_migrate ()
#3 0x0000000000401968 in foo ()
#4 0x00000000004011fa in thread_wrapper ()
#5 0x00007ffff77d5700 in ?? ()
#6 0x00007ffff77d5700 in ?? ()
#7 0x8b612a9b2515ba2f in ?? ()
#8 0x00007fffffffd3fe in ?? ()
#9 0x00007fffffffd3ff in ?? ()
#10 0x00007fffffffd4a0 in ?? ()
#11 0x00007ffff77d4fc0 in ?? ()
#12 0x749ec461bb15ba2f in ?? ()
#13 0x749ec5ed87c7ba2f in ?? ()
#14 0x570d777500000000 in ?? ()
#15 0x0000000000000000 in ?? ()
```

This supported the conclusion that the pthread runtime could interfere
with the migrated stack when the supplied region was too close to the
thread's immediate runtime stack usage.

## 5. App4 -- Middle-Machine Exit Failure

``` text
Hostname: e5-cse-135-08.cse.psu.edu
Bar: Value of A = 4
Hostname: e5-cse-135-08.cse.psu.edu
Bar: Value of A = 5
Hostname: e5-cse-135-08.cse.psu.edu

Thread 2 "app4" received signal SIGSEGV, Segmentation fault.
0x00007ffff678cacf in uw_frame_state_for () from /lib64/libgcc_s.so.1
```

Backtrace:

``` text
#0  uw_frame_state_for ()
#1  _Unwind_ForcedUnwind_Phase2 ()
#2  _Unwind_ForcedUnwind ()
#3  __pthread_unwind ()
#4  pthread_exit ()
#5  psu_thread_migrate ()
#6  bar ()
#7  bar ()
#8  bar ()
#9  bar ()
#10 bar ()
#11 thread_wrapper ()
#12 0x00007f6397b251ca in ?? ()
#13 0x0000000000000000 in ?? ()
```

The application had executed through the nested calls correctly. The
failure occurred during `pthread_exit()` and its forced-unwind path,
which led to the final saved-context/thread-wrapper exit handling.

## 6. Representative Stack-Relocation Values

``` text
Source stack address: 0x7f8e0f5c2000
Source stack size:    8388608
Source RSP:           0x7f8e0fdc0a80
Source RBP:           0x7f8e0fdc0ed0

Destination stack:    0x7ffff6fd6010
RSP offset:           0x7fea80
RBP offset:           0x7feed0

Destination RSP:      0x7ffff77d4a90
Destination RBP:      0x7ffff77d4ee0
```

These values were used to verify that the stack-relative register
offsets were being calculated consistently when moving the stack to a
new destination address.

## 7. Debugging Resources Consulted

During the stack setup investigation, the team consulted
documentation/resources related to `pthread_attr_setstack()`, Linux
pthread stack configuration, and GDB facilities for inspecting
registers, process mappings, stack traces, and memory.

The logs above are the main captured outputs currently available from
the project debugging process.
