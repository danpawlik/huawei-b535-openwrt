/* SPDX-License-Identifier: GPL-2.0-only
 * Explicit fixed-block offline pilot. Generic MTD remains read-only.
 * Compile gate and boot-time runtime gate both default OFF. No reset API.
 */
#include "b535-online-pilot/online-pilot.c"
#include "b535-online-pilot/native-record-spare32.c"
static bool online_pilot_arm;
module_param_named(online_pilot_arm, online_pilot_arm, bool, 0400);
MODULE_PARM_DESC(online_pilot_arm, "Default OFF: one fixed ONLINE page program, verified cleanup erase");
static bool online_pilot_claimed, online_pilot_verified, online_pilot_clean;
static unsigned online_pilot_issued;
static u32 online_pilot_token;
static int online_pilot_result;
static u32 online_pilot_readl(void *ctx,u32 off)
{struct hi6932_nand_ro *h=ctx;return readl(h->regs+off);}
static void online_pilot_writel(void *ctx,u32 off,u32 value)
{struct hi6932_nand_ro *h=ctx;writel(value,h->regs+off);}
static void online_pilot_copy(void *ctx,const u8 *src,u32 n)
{struct hi6932_nand_ro *h=ctx;memcpy_toio(h->buffer,src,n);}
static int online_pilot_wait(void *ctx)
{return hi6932_nand_ro_wait(ctx);}
static int online_pilot_read(void *ctx,u32 row,u8 out[2112])
{
 struct hi6932_nand_ro *h=ctx;int rc=hi6932_nand_ro_page(h,row,true,false);
 if(!rc)memcpy(out,h->page,2112);
 return rc;
}
static struct b535_pilot_ops online_pilot_ops(struct hi6932_nand_ro *h)
{
 return (struct b535_pilot_ops){.reg_read=online_pilot_readl,.reg_write=online_pilot_writel,
 .copy_to=online_pilot_copy,.wait=online_pilot_wait,.read_raw=online_pilot_read,
 .scratch=h->pilot_scratch,.ctx=h,.lock_held=mutex_is_locked(&h->lock),
 .issued=&online_pilot_issued,.faulted=&h->faulted};
}
static int online_pilot_gate(struct hi6932_nand_ro *h)
{
 lockdep_assert_held(&h->lock);
 if(!B535_ONLINE_PILOT_ENABLE||!online_pilot_arm)return -EROFS;
 if(b535_hw_unknown||h->faulted||b535_online_pilot_faulted())return -EIO;
 if(h->writer_active)return -EBUSY;
 /* Reuse exact fixed 41-partition geometry binding, never broaden MTD access. */
 if(!h->writer_roles_valid||b535_writer_DT_binding(h)||
 h->mtd.size!=B535_CHIP_SIZE||h->mtd.erasesize!=B535_ERASE_SIZE||
 h->mtd.writesize!=B535_PAGE_DATA||(h->mtd.flags&MTD_WRITEABLE))return -EPERM;
 return 0;
}
static int online_pilot_finish(struct hi6932_nand_ro *h,int rc)
{
 if(h->faulted||b535_online_pilot_faulted())b535_hw_unknown=true;
 online_pilot_result=rc;return rc;
}
/* Fixed public test payload; sequence=0 tags are invalid to YAFFS2.
 * No user-controlled address, payload, metadata or erase target is accepted. */
static void online_pilot_source(struct hi6932_nand_ro *h)
{
 unsigned i;
 for(i=0;i<2048;i++)h->pilot_source[i]=(u8)(i*37u+0x53u);
 memcpy(h->pilot_source,"B535 ONLINE SPARE PILOT v1",25);
 memset(h->pilot_source+2048,0xff,32);
 memset(h->pilot_source+2052,0,16);
 h->pilot_source[2056]=0x53;h->pilot_source[2060]=1;h->pilot_source[2065]=8;
}
static ssize_t online_pilot_status_show(struct device *dev,struct device_attribute *attr,char *buf)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);ssize_t n;
 mutex_lock(&h->lock);
 n=b535_sysfs_emit(buf,"compiled=%u armed=%u offset=0x%x length=0x%x claimed=%u issued=%u token=%08x verified=%u clean=%u result=%d faulted=%u unknown=%u\n",
 B535_ONLINE_PILOT_ENABLE,online_pilot_arm,B535_ONLINE_PILOT_OFF,B535_ERASE_SIZE,
 online_pilot_claimed,online_pilot_issued,online_pilot_token,online_pilot_verified,
 online_pilot_clean,online_pilot_result,h->faulted||b535_online_pilot_faulted(),b535_hw_unknown);
 mutex_unlock(&h->lock);return n;
}
static DEVICE_ATTR_RO(online_pilot_status);
static ssize_t online_pilot_program_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);struct b535_pilot_ops ops;int rc;
 if(!sysfs_streq(buf,"program"))return -EINVAL;
 mutex_lock(&h->lock);rc=online_pilot_gate(h);if(rc)goto out;
 if(online_pilot_claimed){rc=-EROFS;goto out;}
 online_pilot_claimed=true;online_pilot_source(h);
 rc=b535_native_record_encode_spare32_buf(h->software_bch,h->pilot_source,h->pilot_source+2048,h->pilot_expected,h->witness_data);
 if(rc)goto out;
 ops=online_pilot_ops(h);
 rc=b535_online_pilot_program(&ops,B535_ONLINE_PILOT_OFF,h->pilot_source,h->pilot_source+2048,&online_pilot_token);
 out:rc=online_pilot_finish(h,rc);mutex_unlock(&h->lock);return rc?rc:count;
}
static DEVICE_ATTR_WO(online_pilot_program);
static ssize_t online_pilot_verify_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);int rc;
 if(!sysfs_streq(buf,"verify"))return -EINVAL;
 mutex_lock(&h->lock);rc=online_pilot_gate(h);if(rc)goto out;
 if(!online_pilot_token||online_pilot_verified||online_pilot_clean){rc=-EPERM;goto out;}
 online_pilot_source(h);
 rc=b535_native_record_encode_spare32_buf(h->software_bch,h->pilot_source,h->pilot_source+2048,h->pilot_expected,h->witness_data);
 if(rc)goto out;
 rc=hi6932_nand_ro_page(h,B535_ONLINE_PILOT_PAGE,false,false);
 if(rc||h->corrected_ecc_code!=0||memcmp(h->page,h->pilot_source,2080)){rc=-EBADMSG;goto fault;}
 rc=hi6932_nand_ro_page(h,B535_ONLINE_PILOT_PAGE,true,false);
 if(rc||memcmp(h->page,h->pilot_expected,2112)){rc=-EBADMSG;goto fault;}
 rc=b535_online_pilot_ack(online_pilot_token);
 if(!rc)online_pilot_verified=true;
 goto out;
 fault:h->faulted=true;b535_hw_unknown=true;
 out:rc=online_pilot_finish(h,rc);mutex_unlock(&h->lock);return rc?rc:count;
}
static DEVICE_ATTR_WO(online_pilot_verify);
static ssize_t online_pilot_erase_store(struct device *dev,struct device_attribute *attr,const char *buf,size_t count)
{
 struct hi6932_nand_ro *h=dev_get_drvdata(dev);struct b535_pilot_ops ops;unsigned i;int rc;
 if(!sysfs_streq(buf,"erase"))return -EINVAL;
 mutex_lock(&h->lock);rc=online_pilot_gate(h);if(rc)goto out;
 if(!online_pilot_verified||online_pilot_clean){rc=-EPERM;goto out;}
 ops=online_pilot_ops(h);
 rc=b535_online_pilot_erase(&ops,B535_ONLINE_PILOT_OFF,B535_ERASE_SIZE,online_pilot_token);
 if(rc)goto out;
 for(i=0;i<64;i++){
  rc=hi6932_nand_ro_page(h,B535_ONLINE_PILOT_PAGE+i,true,false);
  if(rc||memchr_inv(h->page,0xff,2112)){rc=-EBADMSG;h->faulted=true;b535_hw_unknown=true;goto out;}
 }
 online_pilot_clean=true;
 out:rc=online_pilot_finish(h,rc);mutex_unlock(&h->lock);return rc?rc:count;
}
static DEVICE_ATTR_WO(online_pilot_erase);
