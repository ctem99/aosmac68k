/* dhcpc - minimal DHCP client (RFC 2131) for AmiTCP/IP 3.0b2 (bsdsocket.library), aos31mac68k.
 *
 * dhcpc INTERFACE/A,DEVICE/A,UNIT/N,TO/K,TIMEOUT/N
 *   INTERFACE  AmiTCP interface for the generated commands, e.g. dayna4 (AmiTCP:db/interfaces)
 *   DEVICE     its SANA-II driver, e.g. daynaport.device, UNIT (SCSI ID, default 0): the hardware address
 *              (S2_GETSTATIONADDRESS) goes into chaddr and the client identifier
 *   TO         script written on success (default T:dhcp-net): ifconfig, route add default, and
 *              ARexx ADD NAMESERVER / ADD DOMAIN lines for the AMITCP port
 *   TIMEOUT    seconds for the whole exchange (default 30; DISCOVER/REQUEST resent every 4 s)
 * Before it runs the interface must be up with address 0.0.0.0 and 255.255.255.255 must route straight to it:
 *   ifconfig dayna4 0.0.0.0  +  route add -host 255.255.255.255 0.0.0.0 -interface   (as startnet does)
 * so the DISCOVER/REQUEST broadcasts leave with source 0.0.0.0. The broadcast flag is set, so the server
 * answers to 255.255.255.255, which AmiTCP accepts (ip_input) on the socket bound to port 68. Return code 0 = lease written, 5 (WARN) = no lease
 * (the caller falls back to a static configuration with IF WARN), 10 = error.
 * The lease is not renewed: run dhcpc again (or reboot) after the lease time it prints. */
#include "rt.h"

static u8 pkt[576], rx[1024];
static u8 mac[6];
static char line[600];
static u32 tags[6];

static int copyfn(void) { return 1; }          /* SANA-II buffer hooks; no packets are read here */

static int get_mac(const char *dev, u32 unit)
{
	u32 port = CreateMsgPort(), io;
	int ok = 0;
	if (!port) return 0;
	io = CreateIORequest(port, 88);               /* struct IOSana2Req */
	if (io) {
		tags[0] = 0x800B0001; tags[1] = (u32)copyfn;     /* S2_CopyToBuff */
		tags[2] = 0x800B0002; tags[3] = (u32)copyfn;     /* S2_CopyFromBuff */
		tags[4] = 0; tags[5] = 0;
		*(u32 *)(io + 84) = (u32)tags;                    /* ios2_BufferManagement */
		if (OpenDevice(dev, unit, io, 0) == 0) {
			*(u16 *)(io + 28) = 10;                       /* S2_GETSTATIONADDRESS */
			if (DoIO(io) == 0 && *(u8 *)(io + 31) == 0) { mcpy(mac, (u8 *)(io + 40), 6); ok = 1; }
			CloseDevice(io);
		}
		DeleteIORequest(io);
	}
	DeleteMsgPort(port);
	return ok;
}

static u32 xid;
static u8 *opt(u8 *p, u8 code, u8 len, const void *data) { *p++ = code; *p++ = len; mcpy(p, data, len); return p + len; }

static u32 build(int type, u32 reqip, u32 server)
{
	static const u8 prl[7] = { 1, 3, 6, 15, 28, 51, 54 };   /* mask, router, dns, domain, bcast, lease, server */
	u8 *p, cid[7], t = (u8)type;
	u16 maxsz = 576;
	mset(pkt, 0, sizeof pkt);
	pkt[0] = 1; pkt[1] = 1; pkt[2] = 6;              /* BOOTREQUEST, Ethernet */
	mcpy(pkt + 4, &xid, 4);
	pkt[10] = 0x80;                                  /* flags: BROADCAST */
	mcpy(pkt + 28, mac, 6);                          /* chaddr */
	pkt[236] = 99; pkt[237] = 130; pkt[238] = 83; pkt[239] = 99;
	p = pkt + 240;
	p = opt(p, 53, 1, &t);
	cid[0] = 1; mcpy(cid + 1, mac, 6);
	p = opt(p, 61, 7, cid);
	if (reqip) p = opt(p, 50, 4, &reqip);
	if (server) p = opt(p, 54, 4, &server);
	p = opt(p, 57, 2, &maxsz);
	p = opt(p, 55, sizeof prl, prl);
	*p++ = 255;
	return (u32)(p - pkt) < 300 ? 300 : (u32)(p - pkt);
}

struct lease { u32 ip, mask, router, dns[3], server, time; int ndns; char domain[64]; int type; };

static int parse(u32 n, struct lease *l)
{
	u8 *p = rx + 240, *e = rx + n;
	mset(l, 0, sizeof *l);
	if (n < 244 || rx[0] != 2 || rx[1] != 1 || rx[2] != 6) return 0;
	if (rx[4] != ((u8 *)&xid)[0] || rx[5] != ((u8 *)&xid)[1] || rx[6] != ((u8 *)&xid)[2] || rx[7] != ((u8 *)&xid)[3]) return 0;
	if (rx[28] != mac[0] || rx[29] != mac[1] || rx[30] != mac[2] || rx[31] != mac[3] || rx[32] != mac[4] || rx[33] != mac[5]) return 0;
	if (rx[236] != 99 || rx[237] != 130 || rx[238] != 83 || rx[239] != 99) return 0;
	mcpy(&l->ip, rx + 16, 4);
	while (p < e && *p != 255) {
		u8 c = *p++, len;
		if (!c) continue;
		if (p >= e) break;
		len = *p++;
		if (p + len > e) break;
		switch (c) {
		case 53: l->type = p[0]; break;
		case 1:  if (len >= 4) mcpy(&l->mask, p, 4); break;
		case 3:  if (len >= 4) mcpy(&l->router, p, 4); break;
		case 6:  { int i; for (i = 0; i + 4 <= len && l->ndns < 3; i += 4) mcpy(&l->dns[l->ndns++], p + i, 4); } break;
		case 15: { int i; for (i = 0; i < len && i < 63 && p[i] > 32 && p[i] < 127; i++) l->domain[i] = (char)p[i]; l->domain[i] = 0; } break;
		case 51: if (len >= 4) mcpy(&l->time, p, 4); break;
		case 54: if (len >= 4) mcpy(&l->server, p, 4); break;
		}
		p += len;
	}
	return l->type != 0;
}

/* send pkt, then wait for an answer of type want (2 OFFER / 5 ACK, 6 NAK accepted too) */
static int xchg(s32 s, u32 len, int want, struct lease *l, u32 secs)
{
	struct sockaddr_in to;
	u32 rfds[8], tv[2];
	mset(&to, 0, sizeof to);
	to.len = sizeof to; to.family = AF_INET; to.port = 67; to.addr = 0xffffffff;
	if (sendto(s, pkt, len, 0, &to, sizeof to) < 0) { pf("dhcpc: sendto failed, errno %ld\n", (u32)Errno(), 0, 0, 0, 0, 0); return -1; }
	for (;;) {
		s32 n;
		mset(rfds, 0, sizeof rfds);
		rfds[s >> 5] |= 1u << (s & 31);
		tv[0] = secs; tv[1] = 0;
		n = WaitSelect(s + 1, rfds, 0, 0, tv, 0);
		if (n <= 0) return 0;                        /* timeout (or break) */
		n = recvfrom(s, rx, sizeof rx, 0, 0, 0);
		if (n > 0 && parse((u32)n, l) && (l->type == want || l->type == 6)) return 1;
	}
}

ENTRY int _start(void)
{
	static u32 args[5];
	static const char tmpl[] = "INTERFACE/A,DEVICE/A,UNIT/N,TO/K,TIMEOUT/N";
	u32 rd, fh, total, t0[3], t1[3], unit, one = 1;
	const char *ifn, *dev, *to;
	struct lease off, ack;
	struct sockaddr_in me;
	char a[16], b[16], c[16], *q;
	s32 s;
	int rc = 10, phase, i;

	SysBase = *(void **)4;
	DOSBase = (void *)OpenLibrary("dos.library", 37);
	if (!DOSBase) return 20;
	mset(args, 0, sizeof args);
	rd = ReadArgs(tmpl, args, 0);
	if (!rd) { PutStr("dhcpc: bad arguments (INTERFACE/A,DEVICE/A,UNIT/N,TO/K,TIMEOUT/N)\n"); CloseLibrary(DOSBase); return 10; }
	ifn = (const char *)args[0]; dev = (const char *)args[1];
	unit = args[2] ? *(u32 *)args[2] : 0;
	to = args[3] ? (const char *)args[3] : "T:dhcp-net";
	total = args[4] ? *(u32 *)args[4] : 30;
	if (!get_mac(dev, unit)) { pf("dhcpc: cannot read the hardware address of %s unit %ld\n", (u32)dev, unit, 0, 0, 0, 0); goto out; }
	SockBase = (void *)OpenLibrary("bsdsocket.library", 0);
	if (!SockBase) { PutStr("dhcpc: no bsdsocket.library (AmiTCP not running)\n"); goto out; }
	s = socket(AF_INET, SOCK_DGRAM, 0);
	if (s < 0) { PutStr("dhcpc: socket failed\n"); goto out2; }
	setsockopt(s, SOL_SOCKET, SO_BROADCAST, &one, 4);
	mset(&me, 0, sizeof me);
	me.len = sizeof me; me.family = AF_INET; me.port = 68;
	if (bind(s, &me, sizeof me) < 0) { pf("dhcpc: bind to port 68 failed, errno %ld\n", (u32)Errno(), 0, 0, 0, 0, 0); goto out3; }
	DateStamp(t0);
	xid = ((u32)mac[2] << 24 | (u32)mac[3] << 16 | (u32)mac[4] << 8 | mac[5]) ^ (t0[1] << 12) ^ t0[2] ^ (t0[0] << 20);
	pf("dhcpc: %s, hardware address %02lx:%02lx:%02lx:", (u32)ifn, mac[0], mac[1], mac[2], 0, 0);
	pf("%02lx:%02lx:%02lx\n", mac[3], mac[4], mac[5], 0, 0, 0);
	rc = 5;
	for (phase = 0;;) {
		u32 el;
		int r;
		DateStamp(t1);
		el = (t1[0] - t0[0]) * 86400 + (t1[1] - t0[1]) * 60 + (t1[2] / 50) - (t0[2] / 50);
		if (el >= total) { PutStr("dhcpc: no answer from a DHCP server\n"); break; }
		if (phase == 0) {
			r = xchg(s, build(1, 0, 0), 2, &off, 4);           /* DISCOVER -> OFFER */
			if (r < 0) break;
			if (r && off.type == 2 && off.ip) phase = 1;
			continue;
		}
		r = xchg(s, build(3, off.ip, off.server), 5, &ack, 4);    /* REQUEST -> ACK */
		if (r < 0) break;
		if (!r) continue;
		if (ack.type == 6) { PutStr("dhcpc: NAK, starting again\n"); phase = 0; continue; }
		if (!ack.ip) ack.ip = off.ip;
		if (!ack.mask) ack.mask = off.mask;
		if (!ack.mask) ack.mask = 0xffffff00;
		if (!ack.router) ack.router = off.router;
		if (!ack.ndns) { ack.ndns = off.ndns; for (i = 0; i < 3; i++) ack.dns[i] = off.dns[i]; }
		if (!ack.domain[0]) mcpy(ack.domain, off.domain, sizeof ack.domain);
		if (!ack.server) ack.server = off.server;
		q = line;
		q = cat(q, "; written by dhcpc: lease from "); q = cat(q, ipstr(ack.server, a)); q = cat(q, ", ");
		q = catnum(q, ack.time); q = cat(q, " s\nAmiTCP:bin/ifconfig "); q = cat(q, ifn); q = cat(q, " ");
		q = cat(q, ipstr(ack.ip, a)); q = cat(q, " netmask "); q = cat(q, ipstr(ack.mask, b)); q = cat(q, "\n");
		if (ack.router) { q = cat(q, "AmiTCP:bin/route add default "); q = cat(q, ipstr(ack.router, a)); q = cat(q, "\n"); }
		for (i = 0; i < ack.ndns; i++) {
			q = cat(q, "SYS:Rexxc/RX \"ADDRESS AMITCP 'ADD NAMESERVER "); q = cat(q, ipstr(ack.dns[i], a)); q = cat(q, "'\"\n");
		}
		if (ack.domain[0]) { q = cat(q, "SYS:Rexxc/RX \"ADDRESS AMITCP 'ADD DOMAIN "); q = cat(q, ack.domain); q = cat(q, "'\"\n"); }
		fh = Open(to, MODE_NEWFILE);
		if (!fh) { pf("dhcpc: cannot write %s\n", (u32)to, 0, 0, 0, 0, 0); rc = 10; break; }
		Write(fh, line, (u32)(q - line));
		Close(fh);
		pf("dhcpc: lease %s/%s gateway %s", (u32)ipstr(ack.ip, a), (u32)ipstr(ack.mask, b), (u32)ipstr(ack.router, c), 0, 0, 0);
		pf(" dns %s server %s time %lu s\n", (u32)(ack.ndns ? ipstr(ack.dns[0], a) : "-"), (u32)ipstr(ack.server, b), ack.time, 0, 0, 0);
		rc = 0;
		break;
	}
out3:
	CloseSocket(s);
out2:
	CloseLibrary(SockBase);
out:
	FreeArgs(rd);
	CloseLibrary(DOSBase);
	return rc;
}
