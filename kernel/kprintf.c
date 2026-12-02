#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "kprintf.h"
#include "uart.h"

void (*k_putc)(char) = uart_putc;

static void put_uint(uint32_t v, unsigned base, int width, char pad)
{
    char tmp[10];
    int n = 0;
    do {
        uint32_t d = v % base;
        tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= base;
    } while (v);
    while (width-- > n)
        k_putc(pad);
    while (n)
        k_putc(tmp[--n]);
}

void k_printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            k_putc(*fmt);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9')
            width = width * 10 + (*fmt++ - '0');
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            int len = 0;
            while (s[len])
                len++;
            while (width-- > len)
                k_putc(' ');
            while (*s)
                k_putc(*s++);
            break;
        }
        case 'c': k_putc((char)va_arg(ap, int)); break;
        case 'u': put_uint(va_arg(ap, uint32_t), 10, width, pad); break;
        case 'x': put_uint(va_arg(ap, uint32_t), 16, width, pad); break;
        case 'd': {
            int32_t v = va_arg(ap, int32_t);
            if (v < 0) {
                k_putc('-');
                put_uint((uint32_t)-v, 10, width - 1, pad);
            } else {
                put_uint((uint32_t)v, 10, width, pad);
            }
            break;
        }
        case '%': k_putc('%'); break;
        case '\0': fmt--; break;
        default: k_putc('?'); break;
        }
    }
    va_end(ap);
}

/* GCC may emit calls to these for loops and struct copies; there is no libc. */
void *memset(void *d, int c, size_t n)
{
    uint8_t *p = d;
    while (n--)
        *p++ = (uint8_t)c;
    return d;
}

void *memcpy(void *d, const void *s, size_t n)
{
    uint8_t *p = d;
    const uint8_t *q = s;
    while (n--)
        *p++ = *q++;
    return d;
}
