/* aos31mac68k: dummies for hardware the Macintosh does not have. They fail fast and cleanly, so
 * programs never hang on a port that is not there.
 *  - parallel.device (a disk module in 3.1; DEVS:parallel.device would wait forever for a printer's
 *    ACK on the CIA): this resident is found first and every OpenDevice returns IOERR_OPENFAIL. */
#include "devs.h"

u32 macpar_open(u32 base, struct ioreq *io, u32 unit, u32 flags)
{
	(void)base; (void)unit; (void)flags;
	io->error = IOERR_OPENFAIL;
	io->device = 0xFFFFFFFF;
	return (u32)IOERR_OPENFAIL;
}
u32 macpar_close(u32 base, struct ioreq *io) { (void)base; (void)io; return 0; }
void macpar_begin(u32 base, struct ioreq *io) { (void)base; io->error = IOERR_NOCMD; dev_finish(io); }
u32 macpar_abort(u32 base, struct ioreq *io) { (void)base; (void)io; return 0; }

extern const u32 macpar_vectors[];
extern const char par_name[], par_id[];
u32 macpar_init(void)
{
	puts_("[dev] parallel.device 40.1: no parallel port on this machine, OpenDevice fails (IOERR_OPENFAIL)\n");
	return dev_add(macpar_vectors, par_name, par_id, 36);
}
