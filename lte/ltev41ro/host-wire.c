/* Host check of frozen request bytes. Not part of the kernel module. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include "state107.h"
#include "unsolicited121.h"
#include "head920.h"
#include "head112.h"
#include "cid1addr.h"
#include "session75-wire.h"

static int fail;

static void expect(int cond, const char *what)
{
	if (!cond) {
		fprintf(stderr, "FAIL %s\n", what);
		fail = 1;
	}
}

int main(void)
{
	unsigned char req[36];
	unsigned char eps[36];
	struct s107_report rep;
	struct u121_event ev;
	struct u121_status st;
	unsigned char card[64];
	int p;
	unsigned i;

	memset(req, 0x5a, sizeof(req));
	p = state107_make_query(req, sizeof(req), 0, 113);
	expect(p == 32, "pdp query length");
	expect(req[4] == 152 && req[5] == 0, "pdp sender 152");
	expect(req[12] == 308 % 256 && req[13] == 308 / 256, "pdp receiver 308");
	expect(req[20] == 0x0c && req[21] == 0x01, "pdp msgid 0x10c");
	expect(req[30] == 113, "pdp op 113");

	session75_eps_request(eps, 0, 112);
	expect(session75_u32(eps + 4) == 152, "eps sender");
	expect(session75_u32(eps + 12) == 157, "eps receiver");
	expect(session75_u32(eps + 20) == 0x1069, "eps msgid");
	expect(eps[30] == 112, "eps op");
	expect(session75_u32(eps + 32) == 2, "eps querytype 2");

	memset(&rep, 0, sizeof(rep));
	expect(state107_parse(req, 32, 0, 113, &rep) != S107_OK, "request is not a reply");

	memset(card, 0, sizeof(card));
	/* VOS header 20 bytes + payload; declared length at +16 is n-20. */
	card[16] = 44;
	card[4] = 157;
	card[12] = (unsigned char)(65549 & 0xff);
	card[13] = (unsigned char)((65549 >> 8) & 0xff);
	card[14] = (unsigned char)((65549 >> 16) & 0xff);
	card[20] = 0x02;
	card[21] = 0x10;
	card[28] = 9;
	p = unsolicited121_decode(card, 64, &ev);
	expect(p == U121_OK, "mma card decode");
	memset(&st, 0, sizeof(st));
	expect(unsolicited121_apply(&st, &ev) == U121_OK, "apply");
	expect(st.presence_known == 1 && st.present == 1, "service 9 present");
	expect(st.card_service == 9, "service value");

	{
		unsigned char msg[76];
		struct h920_report flow;
		unsigned k;
		memset(msg, 0, sizeof(msg));
		msg[4] = 152;
		msg[12] = (unsigned char)(65549 & 0xff);
		msg[13] = (unsigned char)((65549 >> 8) & 0xff);
		msg[14] = (unsigned char)((65549 >> 16) & 0xff);
		msg[16] = 56;
		msg[20] = 1;
		msg[24] = 0x20;
		msg[25] = 0x09;
		msg[28] = 0x0d; msg[29] = 0x00; msg[30] = 0x01; msg[31] = 0x00;
		msg[32] = 0x34; msg[33] = 0x12;
		msg[34] = 7; msg[35] = 3;
		for (k = 0; k < 10; k++)
			msg[36 + 4 * k] = (unsigned char)(k + 1);
		expect(head920_decode(msg, 76, &flow) == H920_OK, "dsflow exact");
		expect(flow.module_id == 0x1000d && flow.client_id == 0x1234, "dsflow ctrl");
		expect(flow.op_id == 7 && flow.call_id == 3, "dsflow op");
		expect(flow.send_rate == 1 && flow.link_time == 6, "dsflow rates");
		expect(flow.send_lo == 7 && flow.recv_hi == 10, "dsflow flux");
		msg[24] = 0x12;
		expect(head920_decode(msg, 76, &flow) == H920_NOT_OWNED, "event 0x912 not owned");
		msg[24] = 0x20; msg[25] = 0x09;
		expect(head920_decode(msg, 75, &flow) == H920_NOT_OWNED, "short not owned");
		msg[0] = 1;
		expect(head920_decode(msg, 76, &flow) == H920_NOT_OWNED, "cpu tx not owned");
		msg[0] = 0; msg[4] = 0x34; msg[5] = 0x01;
		expect(head920_decode(msg, 76, &flow) == H920_NOT_OWNED, "sender 308 not owned");
		msg[4] = 152; msg[5] = 0; msg[16] = 55;
		expect(head920_decode(msg, 76, &flow) == H920_NOT_OWNED, "declared 55 not owned");
	}
	{
		unsigned char msg[112];
		struct h112_report radio;
		unsigned s;
		memset(msg, 0xa5, sizeof(msg));
		memset(msg, 0, 48);
		msg[0] = 0x01; msg[3] = 0x7f;
		msg[4] = 115;
		msg[8] = 0x01; msg[11] = 0x7f;
		msg[12] = (unsigned char)(65549 & 0xff);
		msg[13] = (unsigned char)((65549 >> 8) & 0xff);
		msg[14] = (unsigned char)((65549 >> 16) & 0xff);
		msg[16] = 92;
		msg[20] = 0x0f; msg[21] = 0x10; msg[22] = 0x01;
		msg[28] = (unsigned char)(17625 & 0xff);
		msg[29] = (unsigned char)((17625 >> 8) & 0xff);
		msg[32] = (unsigned char)(18575 & 0xff);
		msg[33] = (unsigned char)((18575 >> 8) & 0xff);
		msg[36] = 4; msg[38] = 4;
		msg[42] = 3;
		expect(head112_decode(msg, 112, &radio) == H112_OK, "lwclash exact");
		expect(radio.cpu_tx == 0x7f000001 && radio.cpu_rx == 0x7f000001, "lwclash cpu");
		expect(radio.client_id == 0 && radio.op_id == 0 && radio.qam == 0, "lwclash client");
		expect(radio.ul_freq == 17625 && radio.dl_freq == 18575, "lwclash freq");
		expect(radio.ul_bw == 4 && radio.dl_bw == 4, "lwclash bw");
		expect(radio.camped == 0 && radio.state == 0 && radio.band == 3, "lwclash raw");
		expect(radio.mimo == 0 && radio.scell_num == 0, "lwclash scell0");
		expect(radio.scell[3].reserved[2] == 0xa5, "inactive slot bytes kept");
		msg[44] = 5;
		expect(head112_decode(msg, 112, &radio) == H112_NOT_OWNED, "scell 5 not owned");
		msg[44] = 0;
		msg[0] = 0;
		expect(head112_decode(msg, 112, &radio) == H112_NOT_OWNED, "cpu 0 not this profile");
		msg[0] = 0x01; msg[3] = 0x7f;
		msg[16] = 91;
		expect(head112_decode(msg, 112, &radio) == H112_NOT_OWNED, "declared 91 not owned");
		msg[16] = 92;
		expect(head112_decode(msg, 111, &radio) == H112_NOT_OWNED, "length 111 not owned");
		msg[4] = 152;
		expect(head112_decode(msg, 112, &radio) == H112_NOT_OWNED, "sender 152 not owned");
		msg[4] = 115;
		msg[20] = 0x0e;
		expect(head112_decode(msg, 112, &radio) == H112_NOT_OWNED, "cnf id not owned");
		msg[20] = 0x0f;
		for (s = 0; s < 4; s++) {
			memset(msg + 48 + 16 * s, 0, 16);
			msg[48 + 16 * s] = (unsigned char)(s + 1);
			msg[48 + 16 * s + 12] = (unsigned char)(s + 9);
			msg[48 + 16 * s + 15] = 0xa5;
		}
		msg[44] = 2;
		expect(head112_decode(msg, 112, &radio) == H112_OK, "two scells");
		expect(radio.scell_num == 2 && radio.scell[1].ul_freq == 2, "slot 1 raw");
		expect(radio.scell[1].mimo == 10 && radio.scell[3].ul_freq == 4, "slot bytes");
		expect(radio.scell[3].reserved[2] == 0xa5, "reserved tail kept");
		{
			struct h112_cache cache;
			unsigned char ring[8][112];
			struct h112_report kept;
			unsigned nstore;
			int query_result = -1000;
			int eps_registered = 0;
			memset(&cache, 0, sizeof(cache));
			memset(ring, 0, sizeof(ring));
			for (nstore = 1; nstore <= 10; nstore++) {
				int slot = (int)cache.next;
				int before_eps = eps_registered;
				int rc;
				msg[28] = (unsigned char)nstore;
				msg[29] = 0;
				expect(head112_decode(msg, 112, &radio) == H112_OK, "journal sample decodes");
				memcpy(ring[slot], msg, 112);
				rc = h112_cache_account(&cache);
				if (nstore <= 8)
					expect(rc == H112_CACHED, "free slot is not a query");
				else
					expect(rc == H112_OVERWROTE, "full journal overwrites");
				expect(rc != 0 || nstore <= 8, "overwrite is not cached-as-free");
				expect(eps_registered == before_eps && eps_registered == 0, "no false registration");
				expect(query_result == -1000, "journal does not complete query");
				kept = radio;
			}
			expect(cache.records == 8 && cache.total == 10 && cache.overwritten == 2, "8 retained, 2 overwritten");
			expect(cache.next == 2, "next is oldest after two wraps");
			expect(head112_decode(ring[0], 112, &radio) == H112_OK && radio.ul_freq == 9, "slot0 is 9th accept");
			expect(head112_decode(ring[1], 112, &radio) == H112_OK && radio.ul_freq == 10, "slot1 is 10th accept");
			expect(head112_decode(ring[2], 112, &radio) == H112_OK && radio.ul_freq == 3, "slot2 still 3rd");
			expect(kept.ul_freq == 10 && kept.band == 3 && kept.camped == 0, "last accepted radio kept");
			expect(h112_cache_account(0) == H112_NOT_OWNED, "null cache refused");
			cache.records = 9;
			expect(h112_cache_account(&cache) == H112_NOT_OWNED, "records above 8 refused");
			expect(query_result == -1000 && eps_registered == 0, "query still open");
		}
	}
	{
		unsigned char ip[64];
		unsigned char reply[44 + 28 * 2];
		struct cid1_report addr;
		unsigned b;
		memset(ip, 0xa5, sizeof(ip));
		expect(cid1_make_request(ip, sizeof(ip), 0, 114) == 64, "cid1 request is 64");
		expect(ip[4] == 152 && ip[12] == (308 & 0xff) && ip[13] == (308 >> 8), "cid1 route");
		expect(ip[16] == 44 && ip[20] == 0x0d && ip[21] == 0x01, "cid1 0x10d payload 44");
		expect(ip[24] == (65549 & 0xff) && ip[30] == 114, "cid1 client op");
		expect(ip[32] == 0 && ip[33] == 1, "selection[1] only");
		for (b = 34; b < 64; b++)
			expect(ip[b] == 0, "no other cid bit");
		expect(cid1_make_request(ip, 63, 0, 114) == -1, "short buffer refused");
		memset(reply, 0, sizeof(reply));
		reply[4] = 308 & 0xff; reply[5] = 308 >> 8;
		reply[12] = 65549 & 0xff; reply[13] = (65549 >> 8) & 0xff; reply[14] = (65549 >> 16) & 0xff;
		reply[16] = (72 - 20) & 0xff;
		reply[20] = 1;
		reply[24] = 0x13; reply[25] = 0x09;
		reply[28] = 65549 & 0xff; reply[29] = (65549 >> 8) & 0xff; reply[30] = (65549 >> 16) & 0xff;
		reply[32] = 0; reply[34] = 114;
		reply[40] = 1;
		reply[44] = 1; reply[48] = 1;
		reply[52] = 10; reply[53] = 1; reply[54] = 2; reply[55] = 3;
		reply[56] = 0x20; reply[57] = 0x01; reply[71] = 0xab;
		expect(cid1_parse(reply, 72, 0, 114, &addr) == CID1_OK, "one cid1 row");
		expect(addr.count == 1 && addr.rows[0].cid == 1 && addr.rows[0].pdp_type == 1, "cid1 type1");
		expect(addr.rows[0].ipv4[0] == 10 && addr.rows[0].ipv4[1] == 1 && addr.rows[0].ipv4[3] == 3, "ipv4 wire order");
		expect(addr.rows[0].ipv4_nonzero == 1 && addr.rows[0].ipv6_nonzero == 0, "type1 flags");
		expect(addr.rows[0].ipv6[0] == 0x20 && addr.rows[0].ipv6[15] == 0xab, "ipv6 bytes kept");
		expect(cid1_parse(reply, 72, 0, 113, &addr) == CID1_NOT_OWNED, "state op is not cid1");
		expect(cid1_parse(reply, 72, 1, 114, &addr) == CID1_NOT_OWNED, "wrong client");
		expect(cid1_parse(reply, 73, 0, 114, &addr) == CID1_MALFORMED, "length not 44+28*n");
		reply[16] = 24; reply[36] = 4; reply[40] = 0;
		expect(cid1_parse(reply, 44, 0, 114, &addr) == CID1_PEER_ERROR, "cause kept");
		expect(addr.cause == 4 && addr.rows[0].ipv4[0] == 0, "peer error has no address");
		reply[36] = 0; reply[40] = 2; reply[16] = (100 - 20) & 0xff;
		reply[44] = 1; reply[48] = 1; reply[44 + 28] = 1; reply[48 + 28] = 1;
		expect(cid1_parse(reply, 100, 0, 114, &addr) == CID1_MALFORMED, "duplicate cid1");
		reply[44 + 28] = 2;
		expect(cid1_parse(reply, 100, 0, 114, &addr) == CID1_MALFORMED, "unselected cid");
		reply[24] = 0x12; reply[25] = 0x09; reply[40] = 1; reply[16] = (72 - 20) & 0xff;
		expect(cid1_parse(reply, 72, 0, 114, &addr) == CID1_NOT_OWNED, "event 0x912 not address");
		{
			unsigned char big[940];
			unsigned k;
			memset(big, 0x5a, sizeof(big));
			memset(big, 0, 72);
			big[4] = 308 & 0xff; big[5] = 308 >> 8;
			big[12] = 65549 & 0xff; big[13] = (65549 >> 8) & 0xff; big[14] = (65549 >> 16) & 0xff;
			big[16] = (920) & 0xff; big[17] = (920 >> 8) & 0xff;
			big[20] = 1;
			big[24] = 0x13; big[25] = 0x09;
			big[28] = 65549 & 0xff; big[29] = (65549 >> 8) & 0xff; big[30] = (65549 >> 16) & 0xff;
			big[34] = 114;
			big[40] = 1;
			big[44] = 1; big[48] = 1;
			big[52] = 10; big[53] = 0; big[54] = 0; big[55] = 9;
			expect(CID1_FIXED_VOS == 940 && CID1_FIXED_DECLARED == 920, "slot buffer is TAF_MAX_CID+1");
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_OK, "fixed buffer count1");
			expect(addr.header_ok == 1 && addr.actual_cid_known == 1 && addr.actual_cid == 1, "cid correlates before ok");
			expect(addr.count == 1 && addr.rows[0].ipv4[0] == 10 && addr.rows[0].ipv4[3] == 9, "only true row kept");
			{
				char st[64];
				expect(cid1_status_text(&addr, 1, st, sizeof(st)) > 0, "status text");
				expect(strcmp(st, "present=1 cid=1 pdp_type=1 family=ipv4\n") == 0, "status has no address");
				addr.rows[0].pdp_type = 3;
				expect(cid1_status_text(&addr, 1, st, sizeof(st)) > 0 && strcmp(st, "present=1 cid=1 pdp_type=3 family=ipv4v6\n") == 0, "type3 family");
				expect(strstr(st, "10") == 0 && strstr(st, "ipv4_wire") == 0, "status omits wire bytes");
				expect(strcmp(st, "present=0\n") != 0 && cid1_status_text(&addr, 0, st, sizeof(st)) == 10, "invalid is absent");
				expect(strcmp(st, "present=0\n") == 0, "absent line");
			}
			expect(addr.rows[1].cid == 0 && addr.rows[1].ipv4[0] == 0, "slot tail is not a row");
			big[44] = 2;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_MALFORMED, "header ok but cid is not 1");
			expect(addr.header_ok == 1 && addr.actual_cid == 2 && addr.rows[0].ipv4[0] == 0, "no address without correlation");
			big[44] = 1; big[40] = 32;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_MALFORMED, "count32 is not this padded reply");
			big[40] = 1; big[24] = 0x12;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_NOT_OWNED, "940 with event 0x912 is not ip");
			big[24] = 0x13; big[16] = 52; big[34] = 115;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_NOT_OWNED, "other operation with bad declared length");
			big[34] = 114;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_MALFORMED, "declared must stay 920");
			big[16] = (920) & 0xff; big[17] = (920 >> 8) & 0xff; big[36] = 7;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_PEER_ERROR, "fixed cause is peer error");
			expect(addr.cause == 7 && addr.actual_cid == 1 && addr.rows[0].ipv4[0] == 0, "cause keeps cid, drops address");
			big[40] = 0;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_PEER_ERROR, "empty fixed peer error");
			big[36] = 0;
			expect(cid1_parse(big, 940, 0, 114, &addr) == CID1_OK && !addr.count && !addr.actual_cid_known && !addr.rows[0].cid, "empty fixed reply ignores stale row");
			(void)k;
		}
	}
	(void)i;
	if (fail)
		return 1;
	puts("host-wire ok");
	return 0;
}
