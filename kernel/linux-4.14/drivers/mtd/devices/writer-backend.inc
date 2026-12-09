/* SPDX-License-Identifier: GPL-2.0-only */
/* Offline candidate. No sysfs/debug/MTD writer. Target authorization remains 0.
 * Only a complete, continuously locked intent transaction may call transport. */
#define B535_WRITER_HW_ENABLE 1
#if defined(__KERNEL__) && (B535_WRITER_HW_ENABLE != B535_INTENT_HW_ARM)
#error "Backend and intent hardware gates must be enabled together"
#endif
static bool writer_arm;
module_param_named(intent_writer_arm,writer_arm,bool,0400);
MODULE_PARM_DESC(intent_writer_arm,"Default OFF; also requires compiled hardware gate and exact role/format DT");
/* Exact callback table: the ops installed at probe are the only ones that may ever run (checked at every gate and at session grant). */
static int b535_writer_metadata_program(void *opaque,unsigned region,unsigned slot,const u8 payload[2048]);
static int b535_writer_metadata_erase(void *opaque,unsigned region);
static int b535_writer_data_program(void *opaque,unsigned index,unsigned page,const u8 payload[2048]);
static int b535_writer_data_erase(void *opaque,unsigned index);
static bool b535_writer_ops_exact(const struct hi6932_nand_ro *h)
{
 const struct b535_intent_ops *o;
 if(!h->intent||h->intent->opaque!=h)return false;
 o=&h->intent->ops;
 return o->read_page==b535_intent_read_RO&&o->program_once==b535_writer_metadata_program&&
        o->erase_block==b535_writer_metadata_erase&&o->data_program==b535_writer_data_program&&
        o->data_erase==b535_writer_data_erase&&o->data_verify==b535_data_verify_RO&&
        o->data_pristine==b535_data_pristine_RO;
}
static int b535_writer_fault(struct hi6932_nand_ro *h)
{
 b535_hw_unknown=true; /* survives unbind/rebind: the lifetime latch must not live only in devm memory */
 h->intent_faulted=true;
 if(h->intent)h->intent->faulted=1;
 return B535_FAULT;
}
static int b535_writer_gate(struct hi6932_nand_ro *h)
{
 int rc=b535_data_gate(h);
 if(rc)return rc;
 if(!B535_WRITER_HW_ENABLE||!writer_arm||!h->writer_active||!h->writer_roles_valid)return B535_EROFS;
 if(b535_writer_DT_binding(h)||!h->intent||h->intent->faulted||!b535_writer_ops_exact(h)||
    memcmp(h->intent->map,b535_intent_legacy_identity(),32)||
    memcmp(h->intent->bound_role_sha,b535_intent_role_identity(),32))return b535_writer_fault(h);
 if(readl(h->regs)!=0x483||readl(h->regs+0xc4)!=0x222)return b535_writer_fault(h);
 return 0;
}
/* All checks and metadata reload are inside the same lock hold as mutate.
 * A new session cannot clear either lifetime or intent fault latch. */
static int b535_writer_session_begin(struct hi6932_nand_ro *h,unsigned mode)
{
 int rc=b535_data_gate(h);if(rc)return rc;
 if(!B535_WRITER_HW_ENABLE||!writer_arm)return B535_EROFS;
 if(h->writer_active||!h->intent||h->intent->faulted||!b535_writer_ops_exact(h))return b535_writer_fault(h);
 if(b535_writer_DT_binding(h))return B535_EROFS;
 rc=b535_intent_bind_hardware(h->intent,b535_intent_role_identity(),writer_arm);
 if(rc)return rc;
 h->writer_roles_valid=true;h->writer_mode=mode;h->writer_active=true;
 rc=b535_writer_gate(h);if(!rc)rc=b535_intent_load(h->intent);
 if(rc){h->writer_active=false;h->writer_mode=0;return b535_writer_fault(h);}
 return 0;
}
static int b535_writer_ff_tail(struct hi6932_nand_ro *h,u32 offset)
{
 unsigned first=(offset>>11)&63;u32 base=(offset>>11)&~63U;int rc;
 for(unsigned p=first;p<64;p++){
  rc=hi6932_nand_ro_page(h,base+p,true,false);
  if(rc)return b535_writer_fault(h);
  if(memchr_inv(h->page,0xff,2112))return B535_EROFS;
 }
 return 0;
}
/* Conservative contiguous program order: no gaps until chip-specific skip
 * semantics are proved. Never issue an all-FF program (indistinguishable from
 * untouched after journal rotation). A predecessor needs clean ECC+BCH proof. */
static int b535_writer_data_prefix(struct hi6932_nand_ro *h,u32 offset)
{
 int rc;u32 row=offset>>11;
 if(!(row&63))return 0;
 rc=hi6932_nand_ro_page(h,row-1,true,false);if(rc)return b535_writer_fault(h);
 if(!memchr_inv(h->page,0xff,2112))return B535_EROFS;
 rc=hi6932_nand_ro_page(h,row-1,false,false);
 if(rc||h->corrected_ecc_code!=0)return b535_writer_fault(h);
 memcpy(h->bbt_logical,h->page,2048);
 rc=hi6932_nand_ro_page(h,row-1,true,false);if(rc)return b535_writer_fault(h);
 rc=b535_native_record_verify_buf(h->software_bch,h->bbt_logical,h->page,h->witness_data,h->witness_expect);
 return rc?b535_writer_fault(h):0;
}
static int b535_writer_factory(struct hi6932_nand_ro *h,u32 offset)
{
 int rc=hi6932_nand_ro_bad_locked(&h->mtd,offset);
 if(rc<0)return b535_writer_fault(h);
 return rc?B535_EROFS:0;
}
/* Exact native V4 command/address words; bounded polling, never retry.
 * Caller's role callback has physically probed the target immediately before
 * entry. No command/status failure is a proven MEDIA classification. */
static int b535_writer_command(struct hi6932_nand_ro *h,u32 offset,const u8 *payload,bool erase)
{
 u32 saved[ARRAY_SIZE(saved_offsets)],status,row=offset>>11;int rc;
 rc=b535_writer_gate(h);if(rc)return b535_writer_fault(h);
 hi6932_nand_ro_save(h,saved);
 if(saved[0]!=0x483||readl(h->regs+0xc4)!=0x222)return b535_writer_fault(h);
 if(!erase){memset(h->page,0xff,2112);memcpy(h->page,payload,2048);}
 writel(erase?saved[0]&~0xf00:saved[0],h->regs);
 writel(0,h->regs+0x24);writel(2112,h->regs+0x18);
 if(!erase)memcpy_toio(h->buffer,h->page,2112);
 writel(erase?0x70d060:0x701080,h->regs+0xc);
 writel(erase?row:row<<16,h->regs+0x10);
 writel(erase?0:row>>16,h->regs+0x14);
 writel(0x7ff,h->regs+0x2c);
 h->writer_issued++; /* possible mutation counted BEFORE OP */
 writel(erase?0x66d:0xa7d,h->regs+0x1c);
 rc=hi6932_nand_ro_wait(h);
 /* Native V4 treats bit8 as failure after completion, NOT a busy bit.
  * Never poll a reported failure into success. Unknown result fail-stops. */
 if(!rc){status=readl(h->regs+0x20);if(status&BIT(8))rc=B535_FAULT;}
 if(rc){h->faulted=true;return b535_writer_fault(h);} /* NO MMIO/readback/restore */
 h->writer_completed++;
 hi6932_nand_ro_restore(h,saved);
 return 0;
}
static int b535_writer_metadata_program(void *opaque,unsigned region,unsigned slot,const u8 payload[2048])
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int rc;
 rc=b535_writer_gate(h);if(rc)return rc;
 if(!payload||b535_data_overlap(payload,2048,h,sizeof(*h))||
    b535_data_overlap(payload,2048,h->bbt_logical,2048))return b535_writer_fault(h);
 if(!memchr_inv(payload,0xff,2048)||b535_role_metadata_page(region,slot,1,&offset))return b535_writer_fault(h);
 if(h->writer_mode==1||h->writer_mode==2){
  unsigned cursor;
  /* migrate (mode 2) writes only the two intent journals, strictly at their cursor; it never touches a BBT bank */
  if(h->writer_mode==2&&region<2)return b535_writer_fault(h);
  cursor=region<2?h->intent->bbt_view.append[region]:h->intent->intent_used[region-2];
  if(slot!=cursor)return b535_writer_fault(h);
 }

 if(h->writer_mode==3){
  unsigned expected_region=b535_rotation_step==1?3:2;
  if(region<2||region!=expected_region||slot>=2||slot!=b535_rotation_cursor[region-2])return b535_writer_fault(h);
 }
 /* BBT slots 0 AND 1 are immutable, enforced by physical-role as well. */
 rc=b535_writer_factory(h,offset);if(!rc)rc=b535_writer_ff_tail(h,offset);
 if(rc)return b535_writer_fault(h);
 rc=b535_writer_command(h,offset,payload,false);
 if(!rc&&h->writer_mode==3)b535_rotation_cursor[region-2]++;
 return rc;
}
static int b535_writer_metadata_erase(void *opaque,unsigned region)
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int rc=b535_writer_gate(h);unsigned peer;
 if(rc)return rc;
 if(h->writer_mode!=3||b535_rotation_step>=2||region!=(b535_rotation_step==0?3:2)||
    b535_role_metadata_erase(region,&offset))return b535_writer_fault(h);
 if(b535_rotation_step==1&&b535_rotation_cursor[1]!=2)return b535_writer_fault(h);
 peer=region==3?0:1;
 /* Before removing a mirror, prove the other still equals the core's
  * verified image. Each read uses the existing strict ECC+BCH path. */
 for(unsigned page=0;page<64;page++){
  rc=b535_intent_read_RO(h,2+peer,page,h->intent->verify);
  if(rc||memcmp(h->intent->verify,h->intent->intent[peer][page],2048))return b535_writer_fault(h);
 }
 rc=b535_writer_factory(h,offset);if(rc)return b535_writer_fault(h);
 rc=b535_writer_command(h,offset,NULL,true);
 if(!rc){b535_rotation_step++;b535_rotation_cursor[region-2]=0;}
 return rc;
}
static int b535_writer_open_proof(struct hi6932_nand_ro *h,unsigned index,unsigned page)
{
 struct b535_intent_ctx *c=h->intent;int rc;
 if(!c->intent_used[0]||c->intent_used[0]!=c->intent_used[1])return b535_writer_fault(h);
 for(unsigned r=0;r<2;r++){
  unsigned slot=c->intent_used[r]-1;
  rc=b535_intent_read_RO(h,B535_REG_INTENT0+r,slot,c->verify);
  if(rc||memcmp(c->verify,c->intent[r][slot],2048))return b535_writer_fault(h);
 }
 return b535_intent_open_matches(c,index,page)?b535_writer_fault(h):0;
}
static int b535_writer_data_admit(struct hi6932_nand_ro *h,unsigned index,unsigned page,u32 *offset)
{
 int rc=b535_writer_gate(h);if(rc)return rc;
 if(h->writer_mode!=1||index>=27||index!=h->writer_index||page!=h->writer_page||
    (h->intent->retired_either&BIT(index))||
    !(h->intent->quarantine&BIT(index)))return b535_writer_fault(h);
 if(page==B535_PAGE_ERASE)rc=b535_role_data_erase(index,offset);
 else rc=b535_role_data_page(index,page,offset);
 if(rc)return b535_writer_fault(h);
 rc=b535_writer_open_proof(h,index,page);if(rc)return rc;
 rc=b535_writer_factory(h,*offset);
 if(!rc&&page!=B535_PAGE_ERASE)rc=b535_writer_data_prefix(h,*offset);
 if(!rc&&page!=B535_PAGE_ERASE)rc=b535_writer_ff_tail(h,*offset);
 return rc?b535_writer_fault(h):0;
}
static int b535_writer_data_program(void *opaque,unsigned index,unsigned page,const u8 payload[2048])
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int rc;
 if(!payload)return b535_writer_fault(h);
 rc=b535_writer_data_admit(h,index,page,&offset);if(rc)return rc;
 if(payload!=h->write_payload)return b535_writer_fault(h);
 return b535_writer_command(h,offset,payload,false);
}
static int b535_writer_data_erase(void *opaque,unsigned index)
{
 struct hi6932_nand_ro *h=opaque;u32 offset;int rc;
 rc=b535_writer_data_admit(h,index,B535_PAGE_ERASE,&offset);if(rc)return rc;
 return b535_writer_command(h,offset,NULL,true);
}
/* Only transaction entry. No caller may supply shared controller workspace.
 * Copy external payload under lock; writes use stable dedicated buffer.
 * Pre-INTENT physical probes reject repeated/out-of-order pages without retire.
 * metadata_fresh is run by intent_mutate AFTER these probes and before INTENT. */
static int __maybe_unused b535_writer_transaction(struct hi6932_nand_ro *h,unsigned index,unsigned page,const u8 *payload,int *ack)
{
 u32 offset;int rc;
 if(ack)*ack=B535_ACK_NONE;
 if(!h||index>=27||(payload?page>=64:page!=B535_PAGE_ERASE))return B535_EROFS;
 mutex_lock(&h->lock);
 if(b535_data_gate(h)){rc=B535_FAULT;goto out;}
 rc=b535_writer_session_begin(h,1);if(rc)goto out;
 if(payload){
  if(b535_data_overlap(payload,2048,h,sizeof(*h))||
     b535_data_overlap(payload,2048,h->bbt_logical,2048)||
     b535_data_overlap(payload,2048,h->intent,sizeof(*h->intent))){rc=B535_EROFS;goto out;}
  if(!memchr_inv(payload,0xff,2048)){rc=B535_EROFS;goto out;}
  memcpy(h->write_payload,payload,2048);
 }
 if(b535_intent_classify(h->intent,index)!=B535_CLASS_HEALTHY){rc=B535_EROFS;goto out;}
 rc=b535_role_data_page(index,payload?page:0,&offset);if(rc)goto out;
 rc=b535_writer_factory(h,offset);if(rc)goto out;
 if(payload){rc=b535_writer_data_prefix(h,offset);if(!rc)rc=b535_writer_ff_tail(h,offset);if(rc)goto out;}
 h->writer_index=index;h->writer_page=page;
 rc=b535_writer_gate(h);
 if(!rc)rc=b535_intent_mutate(h->intent,index,page,payload?h->write_payload:NULL,ack);
out:
 if(rc&&rc!=B535_EROFS&&rc!=B535_NOSPC)rc=B535_FAULT; /* status/result never carries a raw Linux errno (e.g. -EBADMSG from the verify witness) */
 h->writer_last_result=rc;h->writer_last_ack=ack?*ack:B535_ACK_NONE;
 h->writer_active=false;h->writer_mode=0;
 mutex_unlock(&h->lock);return rc;
}

/* Linux endpoint boundary ONLY. Never feed this mapping back into the ledger:
 * Linux -EIO aliases model MEDIA. Unknown outcomes never invite timeout retry. */
static int b535_writer_errno(int rc)
{
 if(!rc)return 0;
 if(rc==B535_EROFS)return -EROFS;
 if(rc==B535_NOSPC)return -ENOSPC;
 return -EIO;
}
