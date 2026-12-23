"""Disposable direct ledger only. Never migrate an existing journal."""
def apply(root):
    src=root/"src"
    h=src/"proof_ledger.h"
    c=src/"proof_ledger.c"
    header=h.read_text()
    code=c.read_text()
    assert "observed_job" not in header and code.count("G1PL0001")==2
    header=header.replace("    uint8_t proof[GL_RESULT];","    uint8_t proof[GL_RESULT];\n    uint8_t observed_job;")
    header=header.replace("#endif","""/* Both identities must already be independently checked by admission. */
enum gl_verdict pl_commit_origin(void *, const struct ad_job *, uint32_t observed,
                                  uint32_t proof_id, const uint8_t result[GL_RESULT]);
#endif""")
    def edit(old,new):
        nonlocal code
        assert code.count(old)==1,old
        code=code.replace(old,new)
    code=code.replace("G1PL0001","G1PL0002")
    edit("b[507] = 0;", "b[507] = r->observed_job;")
    edit("if (b[506]!=1 || b[507] ||", """r->observed_job=b[507];
    if (b[506]!=1 || !b[507] || b[507]>AD_JOBS || b[507]<get(b+28) ||""")
    edit("return same_job(&old->job,j)", "return old->observed_job==r->observed_job && same_job(&old->job,j)")
    edit("    struct pl_ledger *l=ctx;","""    return pl_commit_origin(ctx,j,j ? j->id : 0,id,proof);
}

_Static_assert(AD_JOBS<=UINT8_MAX,"observation tag width");
enum gl_verdict pl_commit_origin(void *ctx,const struct ad_job *j,uint32_t observed,
                                  uint32_t id,const uint8_t proof[GL_RESULT])
{
    struct pl_ledger *l=ctx;""")
    edit("if (!valid(j,id,proof)) goto fail;", "if (!valid(j,id,proof) || observed<j->id || observed>AD_JOBS) goto fail;")
    edit("struct pl_record r={.job=*j,.proof_id=id};","struct pl_record r={.job=*j,.proof_id=id,.observed_job=observed};")
    edit("if (!same_job(j,&w->record.job)", "if (observed!=w->record.observed_job || !same_job(j,&w->record.job)")
    edit("if (*p.id) return r.verdict;", """if (*p.id) {
        if (l->entries[*p.id-1].r.release!=PL_READY) goto fail;
        return r.verdict;
    }""")
    edit("f.job!=r->job.id", "f.job!=r->observed_job")
    edit("out->row.job=r->job.id;", "out->row.job=r->observed_job;")
    if "preview_head(" in code:
        edit("struct pl_record row={.job=*j,.proof_id=id};","struct pl_record row={.job=*j,.proof_id=id,.observed_job=job};")
        edit("if (j->pool!=h->pool.pool", "if (job>AD_JOBS || j->pool!=h->pool.pool")
    if "pl_parked(" in code:
        edit("first.job!=w->record.job.id", "first.job!=w->record.observed_job")
        edit("head->proof_id!=id", "head->observed_job!=observed || head->proof_id!=id")
    h.write_text(header)
    c.write_text(code)
