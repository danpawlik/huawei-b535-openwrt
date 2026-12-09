#include <assert.h>
#include <stdio.h>
#include "lcacell-confirm.h"

int main(void)
{
 const struct lcacell_route route = {H60_CPU, H60_SENDER, H60_CPU, H60_RECEIVER, 5, 0};
 h112_u8 packet[LCACELL_CONFIRM_WIRE] = {
  [0] = 1, [3] = 0x7f, [4] = 115, [8] = 1, [11] = 0x7f,
  [12] = 13, [14] = 1, [16] = 44,
  [20] = 0x33, [21] = 0x10, [22] = 0x01, [24] = 5,
  [36] = 1, [37] = 1, [38] = 1
 };
 struct lcacell_confirm result;

 assert(lcacell_confirm_decode(packet, sizeof(packet), &route, &result) == H112_OK);
 assert(result.modem_error == 0 && result.cells[1].actived == 1);
 packet[28] = 7;
 assert(lcacell_confirm_decode(packet, sizeof(packet), &route, &result) == H112_OK);
 assert(result.modem_error == 7 && result.cells[1].actived == 0);
 packet[26] = 1;
 assert(lcacell_confirm_decode(packet, sizeof(packet), &route, &result) == H112_NOT_OWNED);
 assert(lcacell_confirm_decode(packet, 60, &route, &result) == H112_NOT_OWNED);
 puts("LCACELL confirmation: valid reply, modem error, mismatched operation, and wrong size passed");
}
