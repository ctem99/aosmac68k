/* httpget - fetch a URL path over HTTP/1.0 with bsdsocket.library (AmiTCP), aos31mac68k.
 * httpget HOST/A,PATH,PORT/K/N,TO/K
 *   HOST dotted address or name, PATH default "/", PORT default 80, TO file for the body
 *   (default: the body goes to the console). Prints the status line and the byte count.
 * Return code 0 = HTTP 2xx, 5 = other status, 10 = no connection. */
#include "rt.h"

static u8 buf[4096];

ENTRY int _start(void)
{
	static u32 args[4];
	static const char tmpl[] = "HOST/A,PATH,PORT/K/N,TO/K";
	struct sockaddr_in sa;
	u32 rd, out, fh = 0, port, addr, body = 0, total = 0;
	const char *host, *path;
	char *q, req[300], a[16];
	s32 s, n;
	int rc = 10, inhdr = 1, status = 0, gotsl = 0;
	static char sl[80];
	u32 sln = 0, last = 0;

	SysBase = *(void **)4;
	DOSBase = (void *)OpenLibrary("dos.library", 37);
	if (!DOSBase) return 20;
	mset(args, 0, sizeof args);
	rd = ReadArgs(tmpl, args, 0);
	if (!rd) { PutStr("httpget: bad arguments (HOST/A,PATH,PORT/K/N,TO/K)\n"); CloseLibrary(DOSBase); return 10; }
	host = (const char *)args[0];
	path = args[1] ? (const char *)args[1] : "/";
	port = args[2] ? *(u32 *)args[2] : 80;
	out = Output();
	SockBase = (void *)OpenLibrary("bsdsocket.library", 0);
	if (!SockBase) { PutStr("httpget: no bsdsocket.library (AmiTCP not running)\n"); goto done; }
	addr = inet_addr(host);
	if (addr == 0xffffffff) {
		u32 he = gethostbyname(host);                 /* struct hostent: h_addr_list at +16 */
		if (!he) { pf("httpget: unknown host %s\n", (u32)host, 0, 0, 0, 0, 0); goto done2; }
		mcpy(&addr, (void *)**(u32 **)(he + 16), 4);
	}
	s = socket(AF_INET, SOCK_STREAM, 0);
	if (s < 0) { PutStr("httpget: socket failed\n"); goto done2; }
	mset(&sa, 0, sizeof sa);
	sa.len = sizeof sa; sa.family = AF_INET; sa.port = (u16)port; sa.addr = addr;
	if (connect(s, &sa, sizeof sa) < 0) { pf("httpget: connect to %s port %ld failed, errno %ld\n", (u32)ipstr(addr, a), port, (u32)Errno(), 0, 0, 0); goto done3; }
	q = req;
	q = cat(q, "GET "); q = cat(q, path); q = cat(q, " HTTP/1.0\r\nHost: "); q = cat(q, host);
	q = cat(q, "\r\nUser-Agent: httpget (AmigaOS)\r\nConnection: close\r\n\r\n");
	if (send(s, req, (u32)(q - req), 0) != (s32)(q - req)) { PutStr("httpget: send failed\n"); goto done3; }
	if (args[3]) {
		fh = Open((const char *)args[3], MODE_NEWFILE);
		if (!fh) { pf("httpget: cannot write %s\n", args[3], 0, 0, 0, 0, 0); goto done3; }
	}
	rc = 5;
	while ((n = recv(s, buf, sizeof buf, 0)) > 0) {
		u32 i = 0;
		total += (u32)n;
		while (inhdr && i < (u32)n) {             /* status line, then headers up to the empty line */
			u8 ch = buf[i++];
			if (!gotsl) {
				if (ch == '\n') {
					u32 k = 0;
					gotsl = 1;
					while (k < sln && sl[k] != ' ') k++;
					if (k + 3 < sln + 1 && k + 3 <= sln)
						status = (sl[k + 1] - '0') * 100 + (sl[k + 2] - '0') * 10 + (sl[k + 3] - '0');
				} else if (sln < sizeof sl - 1 && ch != '\r') sl[sln++] = (char)ch;
			}
			last = (last << 8) | ch;
			if ((last & 0xffff) == 0x0a0a || last == 0x0d0a0d0a) inhdr = 0;
		}
		if (i < (u32)n) {
			body += (u32)n - i;
			Write(fh ? fh : out, buf + i, (u32)n - i);
		}
	}
	if (fh) Close(fh);
	pf("httpget: HTTP status %ld, %lu body bytes (%lu total) from %s\n", (u32)status, body, total, (u32)ipstr(addr, a), 0, 0);
	if (status >= 200 && status < 300) rc = 0;
done3:
	CloseSocket(s);
done2:
	CloseLibrary(SockBase);
done:
	FreeArgs(rd);
	CloseLibrary(DOSBase);
	return rc;
}
