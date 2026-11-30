/* reboot: ColdReboot test (exec LVO -726). On the first boot of a session (HWINFO[13], the
 * cartridge's boot count, = 1) it logs and calls ColdReboot(); on later boots it only logs.
 * Run it from S:User-Startup. Built by "make reboot" (bench/), position independent, one hunk. */
typedef unsigned int u32;
#define HWINFO ((volatile u32 *)0x00F7F000)
#define RTGINFO ((volatile u32 *)0x00F7F100)
static void say(const char *s) { if (RTGINFO[8]) ((void (*)(const char *))RTGINFO[8])(s); }
int _start(void)
{
	register void *a6 __asm__("a6") = *(void **)4;
	if (HWINFO[13] != 1) { say("[reboot] later boot: no ColdReboot\n"); return 0; }
	say("[reboot] calling ColdReboot()\n");
	__asm__ volatile("jsr -726(%%a6)" : : "a"(a6) : "d0", "d1", "a0", "a1", "memory", "cc");
	return 0;
}
