/* SPDX-License-Identifier: GPL-2.0-only */
#include "lcacell-confirm.h"

static h112_u32 read_le32(const h112_u8 *p)
{
 return (h112_u32)p[0] | ((h112_u32)p[1] << 8) |
  ((h112_u32)p[2] << 16) | ((h112_u32)p[3] << 24);
}

int lcacell_confirm_decode(const h112_u8 *data, h112_u32 size,
 const struct lcacell_route *expected, struct lcacell_confirm *out)
{
 struct lcacell_confirm result = {0};
 unsigned int i;

 if (!data || !expected || !out || size != LCACELL_CONFIRM_WIRE)
  return H112_NOT_OWNED;
 if (read_le32(data) != expected->sender_cpu ||
     read_le32(data + 4) != expected->sender_pid ||
     read_le32(data + 8) != expected->receiver_cpu ||
     read_le32(data + 12) != expected->receiver_pid ||
     read_le32(data + 16) != size - 20 ||
     read_le32(data + 20) != 0x11033 ||
     (data[24] | (data[25] << 8)) != expected->client ||
     data[26] != expected->operation)
  return H112_NOT_OWNED;

 result.modem_error = read_le32(data + 28);
 if (result.modem_error == 0) {
  for (i = 0; i < sizeof(result.cells) / sizeof(result.cells[0]); i++) {
   const h112_u8 *cell = data + 32 + 4 * i;

   if (cell[0] > 1 || cell[1] > 1 || cell[2] > 1)
    return H112_NOT_OWNED;
   result.cells[i] = (struct h60_cell){ cell[0], cell[1], cell[2], cell[3] };
  }
 }
 *out = result;
 return H112_OK;
}
