/* Hardware probe: DAYNA set. BlueSCSI v2 DaynaPORT emulation (firmware v2026.08.17,
 * lib/SCSI2SD/src/firmware/network.c scsiNetworkCommand, network.h): INQUIRY "Dayna" "SCSI/Link"
 * (BlueSCSI_config.h DRIVEINFO_NETWORK; "AmigaNET" for DRIVEINFO_AMIGAWIFI), type 3; $09 = MAC
 * address + three 32-bit counters (18 bytes, counters always 0); $1C Wi-Fi with CDB[1] = 1 scan,
 * 2 scan finished (1 byte), 3 scan results (2-byte length + entries), 4 current network (2-byte
 * length + entry); CDB[3..4] = allocation length. Entry (struct wifi_network_entry, 74 bytes):
 * ssid[64], bssid[6], rssi (s8), channel, flags (bit 0 = secured), pad. $1C/$05 (join) carries a key
 * and is never sent. $0E (enable) has no read form, so the enable state is not readable.
 * SANA-II (sana2.h rev. 2; IOSana2Req: WireError +32, PacketType +36, SrcAddr +40, DstAddr +56,
 * DataLength +72, Data +76, StatData +80, BufferManagement +84; 88 bytes): S2_DEVICEQUERY 9,
 * S2_GETSTATIONADDRESS 10, S2_GETTYPESTATS 20, S2_GETGLOBALSTATS 22, S2_ONEVENT 23 with
 * S2EVENT_ONLINE 8 | S2EVENT_OFFLINE 16 (answered at once for the current state by daynaport.device,
 * boot/net/dayna.c on branch net). Buffer management tags S2_CopyToBuff $800B0001,
 * S2_CopyFromBuff $800B0002 (rt.S bm_nop: no packet is read or written here). */
#include "hwp.h"

s32 scmd(u32 io, const u8 *cdb, u32 clen, u8 *buf, u32 len, int rd, u32 *act, u8 *st);
u32 scsi_open(u32 id, u32 io, s32 *err);
const char *cmd_reason(s32 e, u8 st);
int inquiry(u32 io, u8 *b, char *ven, char *prod, char *rev, int show);
void trimcpy(char *d, const u8 *s, u32 n);
void bm_nop(void);

static void wifi_entry(const u8 *e, int info)
{
	char ss[66];
	trimcpy(ss, e, 64);
	if (info) P(S_DY_INFO, ss, e[64], e[65], e[66], e[67], e[68], e[69], (s32)(s8)e[70], e[71], T(ss[0] && (s8)e[70] ? S_DY_JOINED : S_DY_NOTJOINED));
	else P(S_DY_NET, ss, e[64], e[65], e[66], e[67], e[68], e[69], (s32)(s8)e[70], e[71], e[72] & 1 ? T(S_DY_AUTH) : T(S_EMPTY));
}

void wifi_results(const u8 *b, u32 act)
{
	u32 len = be16(b), i, n;
	if (len > act - 2) len = act - 2;
	n = len / 74;
	P(S_DY_NETS, n, plural(n, S_DY_NET1, S_DY_NETN));
	for (i = 0; i < n; i++) wifi_entry(b + 2 + i * 74, 0);
}

/* SANA-II error and wire error in words (devices/sana2.h S2ERR_*, S2WERR_*) */
static const char *s2err(char *b, u32 n, s32 e, u32 w)
{
	int ei = e == 1 ? S_S2E_1 : e == 3 ? S_S2E_3 : e == 4 ? S_S2E_4 : e == 5 ? S_S2E_5 : e == 6 ? S_S2E_6 : e == 8 ? S_S2E_8 : e == 9 ? S_S2E_9 : e == 10 ? S_S2E_10 : 0;
	int wi = w == 1 ? S_S2W_1 : w == 3 ? S_S2W_3 : w == 5 ? S_S2W_5 : w == 12 ? S_S2W_12 : w == 16 ? S_S2W_16 : 0;
	if (ei && wi) sfmt(b, n, S_SA_ERRW, T(ei), T(wi));
	else if (ei) scpy(b, T(ei), n);
	else sfmt(b, n, S_SA_ERR, e, w);
	return b;
}

static void sana(u32 id)
{
	u8 io[88];
	u32 port, tags[6], dq[9], gs[9], ts[5], lst = 0, i;
	s32 e;
	const char *nm = T(S_DEV_DAYNA);
	head(S_H_SANA, id);
	Forbid();
	for (i = *(u32 *)(SysBase + 350); i && *(u32 *)i; i = *(u32 *)i) if (*(u32 *)(i + 10) && sieq((const char *)*(u32 *)(i + 10), nm)) break;
	Permit();
	if (!i || !*(u32 *)i) {
		lst = DOS(-84, [RD1] = (u32)T(S_DAYNA_PATH), [RD2] = (u32)-2);
		if (!lst) { notdone(S_NOT_OPENED, S_SA_O, T(S_SA_R_NONE)); return; }
		DOS(-90, [RD1] = lst);
		nm = T(S_DAYNA_PATH);
	}
	port = CreateMsgPort();
	mset(io, 0, 88);
	io[8] = 5; *(u32 *)(io + 14) = port; *(u16 *)(io + 18) = 88;
	tags[0] = 0x800B0001; tags[1] = (u32)bm_nop; tags[2] = 0x800B0002; tags[3] = (u32)bm_nop; tags[4] = 0; tags[5] = 0;
	*(u32 *)(io + 84) = (u32)tags;
	e = (s32)(s8)OpenDevice(nm, id, (u32)io, 0);
	if (e) { notdone(S_NOT_OPENED, S_SA_O, ioerr_text(e)); DeleteMsgPort(port); return; }
#define S2DO(cmd) (*(u16 *)(io + 28) = (cmd), io[31] = 0, *(u32 *)(io + 32) = 0, DoIO((u32)io))
#define S2ERR(b) s2err(b, sizeof b, (s32)(s8)io[31], *(u32 *)(io + 32))
	{
		char b[40];
		mset(dq, 0, sizeof dq); dq[0] = 34;
		*(u32 *)(io + 80) = (u32)dq;
		if (S2DO(9)) notdone(S_NOT_READ, S_SA_O_DQ, S2ERR(b));
		else P(S_SA_DQ, dq[2], dq[3], (u32)(*(u16 *)((u8 *)dq + 16)), *(u32 *)((u8 *)dq + 18), *(u32 *)((u8 *)dq + 22), *(u32 *)((u8 *)dq + 26));
		if (S2DO(10)) notdone(S_NOT_READ, S_SA_O_ADDR, S2ERR(b));
		else P(S_SA_ADDR, io[40], io[41], io[42], io[43], io[44], io[45], io[56], io[57], io[58], io[59], io[60], io[61]);
		mset(gs, 0, sizeof gs);
		*(u32 *)(io + 80) = (u32)gs;
		if (S2DO(22)) notdone(S_NOT_READ, S_SA_O_GS, S2ERR(b));
		else P(S_SA_GS, gs[0], gs[1], gs[2], gs[3], gs[5], gs[6], gs[7]);
		mset(ts, 0, sizeof ts);
		*(u32 *)(io + 36) = 0x0800; *(u32 *)(io + 80) = (u32)ts;
		if (S2DO(20)) notdone(S_NOT_READ, S_SA_O_TS, S2ERR(b));
		else P(S_SA_TS, ts[0], ts[1], ts[2], ts[3], ts[4]);
		*(u16 *)(io + 28) = 23; io[31] = 0; *(u32 *)(io + 32) = 8 | 16;
		SendIO((u32)io);
		for (i = 0; i < 5 && !CheckIO((u32)io); i++) Delay(1);
		if (!CheckIO((u32)io)) { AbortIO((u32)io); WaitIO((u32)io); notdone(S_NOT_READ, S_SA_O_ON, T(S_SA_R_PEND)); }
		else {
			WaitIO((u32)io);
			if (io[31]) notdone(S_NOT_READ, S_SA_O_ON, S2ERR(b));
			else P(S_SA_ONLINE, T(*(u32 *)(io + 32) & 8 ? S_SA_ON : S_SA_OFF));
		}
	}
	CloseDevice((u32)io);
	DeleteMsgPort(port);
}

void set_dayna(void)
{
	u32 id, io[12], act, i, fq;
	static u8 b[800];
	u8 st;
	char ven[10], prod[18], rev[6];
	s32 e;
	int found = 0;
	for (id = 0; id < 7; id++) {
		int t;
		if (!scsi_open(id, (u32)io, &e)) continue;
		t = inquiry((u32)io, b, ven, prod, rev, 0);
		if (t != 3 || (!sieq(ven, T(S_VEN_DAYNA)) && !sieq(ven, T(S_VEN_AMIGANET)))) { CloseDevice((u32)io); continue; }
		found = 1;
		head(S_H_DAYNA, id);
		P(S_SC_VPR, ven, prod, rev);
		{
			u8 c[6] = { 0x09, 0, 0, 0, 18, 0 };
			mset(b, 0, 18);
			e = scmd((u32)io, c, 6, b, 18, 1, &act, &st);
			if (e || st || act < 6) notdone(S_NOT_READ, S_DY_O_MAC, e || st ? cmd_reason(e, st) : T(S_SC_R_NODATA));
			else P(S_DY_MAC, b[0], b[1], b[2], b[3], b[4], b[5], be32(b + 6), be32(b + 10), be32(b + 14));
		}
		notdone(S_NOT_READ, S_DY_O_EN, T(S_DY_R_NOQ));
		{
			u8 c[6] = { 0x1C, 0x04, 0, 0, 76, 0 };
			mset(b, 0, 80);
			e = scmd((u32)io, c, 6, b, 76, 1, &act, &st);
			if (e || st || act < 76) notdone(S_NOT_READ, S_DY_O_INFO, e || st ? cmd_reason(e, st) : T(S_SC_R_NODATA));
			else wifi_entry(b + 2, 1);
		}
		if (O.scan) {
			u8 c[6] = { 0x1C, 0x01, 0, 0, 1, 0 };
			u64 e0;
			b[0] = 0;
			e = scmd((u32)io, c, 6, b, 1, 1, &act, &st);
			if (e || st) notdone(S_NOT_RUN, S_DY_O_SCAN, cmd_reason(e, st));
			else {
				u8 c2[6] = { 0x1C, 0x02, 0, 0, 1, 0 }, r = (u8)b[0];
				e0 = eclock(&fq);
				for (i = 0; i < 50; i++) {
					b[0] = 0;
					if (scmd((u32)io, c2, 6, b, 1, 1, &act, &st) == 0 && !st && act && b[0]) break;
					Delay(10);
					if (brk()) break;
				}
				P(S_DY_SCAN, (s32)(s8)r, ms_since(e0, fq));
			}
		} else P(S_DY_SCANNO);
		{
			u8 c[6] = { 0x1C, 0x02, 0, 0, 1, 0 };
			b[0] = 0;
			e = scmd((u32)io, c, 6, b, 1, 1, &act, &st);
			if (!e && !st && act) P(S_DY_DONE, T(b[0] ? S_DY_FIN : S_DY_RUN));
		}
		{
			u8 c[6] = { 0x1C, 0x03, 0, 0x02, 0xE6, 0 };
			mset(b, 0, 742);
			e = scmd((u32)io, c, 6, b, 742, 1, &act, &st);
			if (e || st) notdone(S_NOT_READ, S_DY_O_RES, st == 2 ? T(S_DY_R_SCAN) : cmd_reason(e, st));
			else if (act < 2) notdone(S_NOT_READ, S_DY_O_RES, T(S_SC_R_NODATA));
			else wifi_results(b, act);
		}
		CloseDevice((u32)io);
		sana(id);
	}
	if (!found) { head(S_H_DAYNA0); P(S_DY_NONE); }
}
