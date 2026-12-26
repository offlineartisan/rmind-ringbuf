#ifndef RINGBUF_RATTLE_H
#define RINGBUF_RATTLE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Proved reference model of ringbuf_consume worker ready-offset scan (with registered[] branch).
 * Preconditions: seen_len == regs_len; non-NULL pointers when len > 0.
 */
uint64_t ringbuf_rattle_ready_scan_base(const uint64_t *seen_ptr, size_t seen_len,
                                        const uint8_t *regs_ptr, size_t regs_len,
                                        uint64_t written);

/*
 * Proved optimized worker ready-offset scan omitting the registered[] branch under the
 * sentinel invariant (unregistered workers hold RBUF_OFF_MAX = 0x7fffffffffffffff).
 * Preconditions: written <= RBUF_OFF_MAX; non-NULL seen_ptr when seen_len > 0.
 */
uint64_t ringbuf_rattle_ready_scan_opt(const uint64_t *seen_ptr, size_t seen_len,
                                       uint64_t written);

uint64_t ringbuf_rattle_unlock_off_base(uint64_t next);
uint64_t ringbuf_rattle_unlock_off_opt(uint64_t next);

#ifdef __cplusplus
}
#endif

#endif /* RINGBUF_RATTLE_H */
