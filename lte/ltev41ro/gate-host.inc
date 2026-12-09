static bool lcacell_query_allowed(const u8 *req, unsigned int length,
                                 u32 reply_to, u32 reply_msg)
{
 return length == 36 && reply_to == H60_RECEIVER &&
  reply_msg == 0x11033 && get_unaligned_le32(req + 4) == H60_RECEIVER &&
  get_unaligned_le32(req + 20) == 0x11032 &&
  get_unaligned_le32(req + 24) == H60_RECEIVER &&
  get_unaligned_le32(req + 28) == 0 && get_unaligned_le32(req + 32) == 0;
}
