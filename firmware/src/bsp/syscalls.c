/*
 * syscalls.c - stubs for the newlib file-I/O and heap hooks.
 *
 * The firmware never uses stdio streams: all output goes through
 * serial_write(). newlib-nano still references these from its reentrancy
 * support, and nosys.specs' versions make the linker warn ("_close is not
 * implemented and will always fail"). These say the same thing quietly.
 *
 * _sbrk overrides libnosys's unchecked bump allocator with an explicit bound
 * against the reserved stack window (_estack - _Min_Stack_Size) from
 * stm32g474re_flash.ld, so accidental heap growth can never collide with MSP.
 */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

extern char end;                /* start of heap (stm32g474re_flash.ld) */
extern char _estack;            /* top of RAM / initial MSP             */
extern char _Min_Stack_Size;    /* minimum stack bytes reserved at top  */

void *_sbrk(ptrdiff_t incr)
{
    static char *heap_end;
    if (heap_end == NULL) {
        heap_end = &end;
    }
    const uintptr_t limit = (uintptr_t)&_estack - (uintptr_t)&_Min_Stack_Size;
    if (incr < 0 ? ((uintptr_t)(-incr) > (uintptr_t)(heap_end - &end))
                 : ((uintptr_t)heap_end + (uintptr_t)incr > limit)) {
        errno = ENOMEM;
        return (void *)-1;
    }
    char *prev = heap_end;
    heap_end += incr;
    return prev;
}

int _close(int fd)                          { (void)fd; errno = EBADF; return -1; }
int _read(int fd, char *p, int n)           { (void)fd; (void)p; (void)n; errno = EBADF; return -1; }
int _write(int fd, const char *p, int n)    { (void)fd; (void)p; (void)n; errno = EBADF; return -1; }
int _lseek(int fd, int off, int whence)     { (void)fd; (void)off; (void)whence; errno = EBADF; return -1; }
int _fstat(int fd, struct stat *st)         { (void)fd; st->st_mode = S_IFCHR; return 0; }
int _isatty(int fd)                         { (void)fd; return 1; }
