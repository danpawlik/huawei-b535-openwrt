/* SPDX-License-Identifier: GPL-2.0-only
 * Kernel glue for a separate ONLINE alias mtd_info. Included from
 * hi6932-nand-readonly.c. Master _write_oob/_erase stay -EROFS.
 * Compile gate B535_ONLINE_ALIAS_ENABLE is 1 (online-alias.h); writes are
 * enabled at run time only by hi6932_nand_readonly.online_alias_arm=1.
 */
#include "../mtdcore.h"
#include "b535-online-alias/online-alias.c"

/* Blocks YAFFS retired during this boot. RAM only: no BBM is written to
 * NAND, so a block that failed transiently is tried again after reboot. */
#define B535_ALIAS_BLOCKS (B535_ONLINE_LEN / B535_ERASE_SIZE)
static DECLARE_BITMAP(b535_alias_runtime_bad, B535_ALIAS_BLOCKS);
static bool b535_alias_runtime_isbad(u32 alias_off)
{
	return test_bit(alias_off / B535_ERASE_SIZE, b535_alias_runtime_bad);
}

static bool online_alias_arm;
module_param_named(online_alias_arm, online_alias_arm, bool, 0400);
MODULE_PARM_DESC(online_alias_arm,
	"Default OFF: register a separate ONLINE-only writable MTD alias");

static u32 alias_reg_read(void *ctx, u32 off)
{
	struct hi6932_nand_ro *h = ctx;

	return readl(h->regs + off);
}
static void alias_reg_write(void *ctx, u32 off, u32 val)
{
	struct hi6932_nand_ro *h = ctx;

	writel(val, h->regs + off);
}
static void alias_copy_to(void *ctx, const u8 *src, u32 n)
{
	struct hi6932_nand_ro *h = ctx;

	memcpy_toio(h->buffer, src, n);
}
static int alias_wait(void *ctx)
{
	return hi6932_nand_ro_wait(ctx);
}
static int alias_read_raw(void *ctx, u32 row, u8 out[2112])
{
	struct hi6932_nand_ro *h = ctx;
	int rc = hi6932_nand_ro_page(h, row, true, false);

	if (!rc)
		memcpy(out, h->page, 2112);
	return rc;
}
static int alias_read_normal(void *ctx, u32 row, u8 out[2080], u32 *ecc_code)
{
	struct hi6932_nand_ro *h = ctx;
	int rc = hi6932_nand_ro_page(h, row, false, false);

	if (ecc_code)
		*ecc_code = h->corrected_ecc_code;
	if (!rc)
		memcpy(out, h->page, 2080);
	return rc;
}
static int alias_factory_bad(void *ctx, u32 chip_off)
{
	struct hi6932_nand_ro *h = ctx;

	return hi6932_nand_ro_bad_locked(&h->mtd, chip_off);
}
static int alias_encode(void *ctx, const u8 logical[2048],
	const u8 spare32[32], u8 raw[2112])
{
	struct hi6932_nand_ro *h = ctx;

	return b535_native_record_encode_spare32_buf(h->software_bch,
		logical, spare32, raw, h->witness_data);
}
static struct b535_alias_ops alias_ops(struct hi6932_nand_ro *h)
{
	return (struct b535_alias_ops){
		.reg_read = alias_reg_read,
		.reg_write = alias_reg_write,
		.copy_to = alias_copy_to,
		.wait = alias_wait,
		.read_raw = alias_read_raw,
		.read_normal = alias_read_normal,
		.factory_bad = alias_factory_bad,
		.encode = alias_encode,
		.expected = h->alias_expected,
		.normal = h->alias_normal,
		.scratch = h->alias_scratch,
		.ctx = h,
		.lock_held = mutex_is_locked(&h->lock),
		.issued = &h->alias_issued,
		.faulted = &h->faulted,
	};
}

static int b535_alias_oob_free(struct mtd_info *mtd, int section,
	struct mtd_oob_region *region)
{
	if (section)
		return -ERANGE;
	region->offset = B535_AUTO_OFF;
	region->length = B535_AUTO_TAG;
	return 0;
}
static int b535_alias_oob_ecc(struct mtd_info *mtd, int section,
	struct mtd_oob_region *region)
{
	(void)mtd;
	(void)section;
	(void)region;
	return -ERANGE;
}
static const struct mtd_ooblayout_ops b535_alias_ooblayout = {
	.free = b535_alias_oob_free,
	.ecc = b535_alias_oob_ecc,
};

static bool b535_online_mtd_busy(void)
{
	struct mtd_info *m;
	bool busy = false;

	lockdep_assert_held(&mtd_table_mutex);
	mtd_for_each_device(m) {
		if (m && m->name && !strcmp(m->name, "online") && m->usecount > 0)
			busy = true;
	}
	return busy;
}

static int b535_alias_mutation_gate(struct hi6932_nand_ro *h)
{
 lockdep_assert_held(&h->lock);lockdep_assert_held(&mtd_table_mutex);
 if(!B535_ONLINE_ALIAS_ENABLE||!online_alias_arm||!h->alias_registered)return -EROFS;
 if(b535_hw_unknown||h->faulted||b535_alias_faulted())return -EIO;
 if(h->writer_active)return -EBUSY;
 if(b535_online_mtd_busy())return -EBUSY;
 if(!h->writer_roles_valid||b535_writer_DT_binding(h)||(h->mtd.flags&MTD_WRITEABLE))return -EPERM;
 return 0;
}

static int b535_alias_read_oob(struct mtd_info *mtd,loff_t from,struct mtd_oob_ops *ops)
{
 struct hi6932_nand_ro *h=mtd->priv;
 size_t left=ops->len,oob_left=ops->ooblen,oob_offset=ops->ooboffs;
 unsigned int page,offset,capacity;
 int ret=0,max_errors=0;
 bool raw=ops->mode==MTD_OPS_RAW;
 struct mtd_ecc_stats previous;
 ops->retlen=0; ops->oobretlen=0;
 if (ops->mode!=MTD_OPS_PLACE_OOB && ops->mode!=MTD_OPS_AUTO_OOB && !raw) return -EINVAL;
 if ((left&&!ops->datbuf)||(oob_left&&!ops->oobbuf)||from<0||(u64)from>mtd->size||left>mtd->size-(u64)from) return -EINVAL;
 capacity=ops->mode==MTD_OPS_AUTO_OOB ? 16 : 64;
 if (oob_left && (oob_offset>=capacity || (u64)from>=mtd->size)) return -EINVAL;
 page=(from+B535_ONLINE_START)>>11; offset=from&2047;
 mutex_lock(&h->lock);
 previous=h->mtd.ecc_stats;
 while (left||oob_left) {
  size_t bytes=min_t(size_t,left,2048-offset);
  size_t spare=min_t(size_t,oob_left,capacity-oob_offset);
  unsigned int spare_base=2048+(ops->mode==MTD_OPS_AUTO_OOB ? 4 : 0);
  if (page>=B535_ONLINE_END/2048) {ret=-EINVAL;break;}
  ret=hi6932_nand_ro_page(h,page,raw,true);
  if (ret<0) break;
  max_errors=max(max_errors,ret);
  if (bytes) memcpy(ops->datbuf+ops->retlen,h->page+offset,bytes);
  if (spare) memcpy(ops->oobbuf+ops->oobretlen,h->page+spare_base+oob_offset,spare);
  ops->retlen+=bytes; left-=bytes;
  ops->oobretlen+=spare; oob_left-=spare;
  page++; offset=0; oob_offset=0;
 }
 mtd->ecc_stats.corrected+=h->mtd.ecc_stats.corrected-previous.corrected;
 mtd->ecc_stats.failed+=h->mtd.ecc_stats.failed-previous.failed;
 mutex_unlock(&h->lock);
 return ret<0 ? ret : max_errors;
}

static int b535_alias_write_oob(struct mtd_info *mtd, loff_t to,
	struct mtd_oob_ops *ops)
{
	struct hi6932_nand_ro *h = mtd->priv;
	struct b535_alias_write w = {0};
	struct b535_alias_ops opsw;
	int rc;

	ops->retlen = 0;
	ops->oobretlen = 0;
	if (to<0 || (u64)to>=mtd->size || ops->len>mtd->size-(u64)to)
		return -EINVAL;
	if (!ops->datbuf || ops->len != B535_PAGE_DATA)
		return -EOPNOTSUPP;
	if (ops->mode == MTD_OPS_RAW)
		return -EOPNOTSUPP;
	if (ops->mode == MTD_OPS_AUTO_OOB)
		w.mode = B535_ALIAS_MODE_AUTO;
	else if (ops->mode == MTD_OPS_PLACE_OOB)
		w.mode = B535_ALIAS_MODE_PLACE32;
	else
		return -EOPNOTSUPP;
	w.alias_off = (uint32_t)to;
	w.len = ops->len;
	w.data = ops->datbuf;
	w.oob = ops->oobbuf;
	w.ooblen = ops->ooblen;
	w.ooboffs = ops->ooboffs;
	mutex_lock(&mtd_table_mutex);
	mutex_lock(&h->lock);
	rc = b535_alias_mutation_gate(h); if(rc)goto out;
	if (h->writer_active) {
		rc = -EBUSY;
		goto out;
	}
	if (b535_hw_unknown || h->faulted || b535_alias_faulted() ||
	    b535_alias_runtime_isbad(to)) {
		rc = -EIO;
		goto out;
	}
	opsw = alias_ops(h);
	rc = b535_alias_program(&opsw, &w);
	if (!rc) {
		h->alias_programs++;
		ops->retlen = ops->len;
		ops->oobretlen = ops->ooblen;
	}
	if (h->faulted || b535_alias_faulted())
		b535_hw_unknown = true;
out:
	h->alias_last_result=rc;
	mutex_unlock(&h->lock);
	mutex_unlock(&mtd_table_mutex);
	return rc;
}

static int b535_alias_erase_cb(struct mtd_info *mtd, struct erase_info *instr)
{
	struct hi6932_nand_ro *h = mtd->priv;
	struct b535_alias_ops opsw;
	int rc;
	/* 4.14 completion dereferences instr->mtd. Refuse malformed callers
	 * before any hardware mutation, rather than failing after erase. */
	if (instr->mtd != mtd)
		return -EINVAL;

	mutex_lock(&mtd_table_mutex);
	mutex_lock(&h->lock);
	rc = b535_alias_mutation_gate(h); if(rc)goto out;
	if (h->writer_active) {
		rc = -EBUSY;
		goto out;
	}
	if (b535_hw_unknown || h->faulted || b535_alias_faulted()) {
		rc = -EIO;
		goto out;
	}
	if(instr->addr>=mtd->size || instr->len>mtd->size-instr->addr){rc=-EINVAL;goto out;}
	{ u64 o; for (o = instr->addr; o < instr->addr + instr->len; o += B535_ERASE_SIZE)
		if (b535_alias_runtime_isbad(o)) { instr->fail_addr = o; rc = -EIO; goto out; } }
	opsw = alias_ops(h);
	rc = b535_alias_erase(&opsw, (uint32_t)instr->addr, (uint32_t)instr->len);
	if(!rc)h->alias_erases+=instr->len/B535_ERASE_SIZE;
	else instr->fail_addr=instr->addr;
	if (h->faulted || b535_alias_faulted())
		b535_hw_unknown = true;
out:
	h->alias_last_result=rc;
	mutex_unlock(&h->lock);
	mutex_unlock(&mtd_table_mutex);
	/* Linux 4.14 requires explicit asynchronous-erase completion even
	 * when this controller executes synchronously. Invoke after unlocking. */
	instr->state = rc ? MTD_ERASE_FAILED : MTD_ERASE_DONE;
	if (!rc)
		mtd_erase_callback(instr);
	return rc;
}

static int b535_alias_block_isbad(struct mtd_info *mtd, loff_t ofs)
{
	struct hi6932_nand_ro *h = mtd->priv;
	uint32_t chip;
	int rc;

	if(ofs<0 || (u64)ofs>=mtd->size)return -EINVAL;
	rc = b535_alias_map((uint32_t)ofs, 1, &chip);
	if (rc)
		return rc;
	if (b535_alias_runtime_isbad(ofs))
		return 1;
	mutex_lock(&h->lock);
	rc = hi6932_nand_ro_bad_locked(&h->mtd, chip);
	mutex_unlock(&h->lock);
	return rc;
}

static int b535_alias_block_markbad(struct mtd_info *mtd, loff_t ofs)
{
	struct hi6932_nand_ro *h = mtd->priv;

	if (ofs < 0 || (u64)ofs >= mtd->size)
		return -EINVAL;
	if (!test_and_set_bit((u32)ofs / B535_ERASE_SIZE, b535_alias_runtime_bad))
		dev_warn(h->mtd.dev.parent,
			 "ONLINE alias block 0x%llx retired until reboot (RAM only)\n",
			 (unsigned long long)ofs);
	return 0;
}

static int b535_online_alias_register(struct hi6932_nand_ro *h)
{
	int rc;

	mutex_lock(&mtd_table_mutex);
	rc = b535_alias_register_ok(B535_ONLINE_ALIAS_ENABLE, online_alias_arm,
		b535_online_mtd_busy(), !!(h->mtd.flags & MTD_WRITEABLE));
	mutex_unlock(&mtd_table_mutex);
	h->alias_registration_result=rc;
	if (rc) {
		dev_info(h->mtd.dev.parent,
			"ONLINE alias not registered (default-OFF or busy/RO parent) rc=%d\n",
			rc);
		return 0;
	}
	if (h->mtd.size != B535_CHIP_SIZE || h->mtd.erasesize != B535_ERASE_SIZE ||
	    h->mtd.writesize != B535_PAGE_DATA || !h->writer_roles_valid)
		return 0;
	memset(&h->alias_mtd, 0, sizeof(h->alias_mtd));
	h->alias_mtd.name = "b535-online-alias";
	h->alias_mtd.type = MTD_NANDFLASH;
	h->alias_mtd.flags = MTD_CAP_NANDFLASH;
	h->alias_mtd.size = B535_ONLINE_LEN;
	h->alias_mtd.erasesize = B535_ERASE_SIZE;
	h->alias_mtd.writesize = B535_PAGE_DATA;
	h->alias_mtd.writebufsize = B535_PAGE_DATA;
	h->alias_mtd.oobsize = 64;
	h->alias_mtd.oobavail = B535_AUTO_TAG;
	h->alias_mtd.ecc_strength = 4;
	h->alias_mtd.ecc_step_size = 1024;
	h->alias_mtd.owner = THIS_MODULE;
	h->alias_mtd.dev.parent = h->mtd.dev.parent;
	h->alias_mtd.priv = h;
	mtd_set_ooblayout(&h->alias_mtd, &b535_alias_ooblayout);
	h->alias_mtd._read = b535_mtd_read_414;
	h->alias_mtd._read_oob = b535_alias_read_oob;
	h->alias_mtd._write_oob = b535_alias_write_oob;
	h->alias_mtd._erase = b535_alias_erase_cb;
	h->alias_mtd._block_isbad = b535_alias_block_isbad;
	h->alias_mtd._block_markbad = b535_alias_block_markbad;
	rc = add_mtd_device(&h->alias_mtd);
	h->alias_registration_result=rc;
	if (rc)
		return rc;
	h->alias_registered = true;
	dev_warn(h->mtd.dev.parent,
		"ONLINE alias registered; generic YAFFS/MTD contracts remain unsupported\n");
	return 0;
}

static void b535_online_alias_unregister(struct hi6932_nand_ro *h)
{
	if (h->alias_registered) {
		del_mtd_device(&h->alias_mtd);
		h->alias_registered = false;
	}
}

static ssize_t online_alias_status_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);ssize_t n;
 mutex_lock(&h->lock);
 n=b535_sysfs_emit(buf,"compiled=%u armed=%u registered=%u registration_result=%d issued=%u programs=%u erases=%u result=%d faulted=%u unknown=%u parent_ro=%u offset=0x%x length=0x%x\n",B535_ONLINE_ALIAS_ENABLE,online_alias_arm,h->alias_registered,h->alias_registration_result,h->alias_issued,h->alias_programs,h->alias_erases,h->alias_last_result,h->faulted||b535_alias_faulted(),b535_hw_unknown,!(h->mtd.flags&MTD_WRITEABLE),B535_ONLINE_START,B535_ONLINE_LEN);
 mutex_unlock(&h->lock);return n;
}
static DEVICE_ATTR_RO(online_alias_status);
