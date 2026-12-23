"""Apply to disposable dual-ledger hosts with staged preview."""
def apply(root):
    src=root/"src"
    def edit(name,old,new):
        p=src/name
        s=p.read_text()
        assert s.count(old)==1,old
        p.write_text(s.replace(old,new))
    c="admission.c"
    edit(c,'#include "admission.h"','#include "proof_ledger.h"')
    edit(c,"bool preview)","bool preview, uint32_t *resolved)")
    edit(c,"proof,false);","proof,false,NULL);")
    edit(c,"proof,true)==","proof,true,NULL)==")
    edit(c,"""        if (!preview) ++a->wrong;
        return GL_INVALID;""","""        /* Keep the observed tag on the ACK. Include revoked work in
         * the uniqueness check. No fallback on incomplete history. */
        const struct ad_job *match=NULL;
        if (a->commit==pl_commit && a->sink && job>1 && job<=a->link.started &&
            a->link.started<=a->link.issued && a->link.issued<=20) {
            for (uint32_t k=1;k<=a->link.issued;k++) {
                const struct ad_job *other=&a->jobs[k%AD_JOBS];
                if (other->id!=k || other->session!=session ||
                    !gl_inner(other->work,GL_WORK)) return GL_INVALID;
                if (k==job || !g1_stage_d_cycle(other->work,proof)) continue;
                if (match) {
                    if (!preview) ++a->ambiguous;
                    return GL_INVALID;
                }
                match=other;
            }
        }
        if (!match || match->id>=job || match->pool!=j->pool) {
            if (!preview) ++a->wrong;
            return GL_INVALID;
        }
        if (!ad_current(a,match)) {
            if (!preview) ++a->stale;
            return GL_STALE;
        }
        j=match;""")
    edit(c,"    if (preview) return GL_ADMITTED;","""    if (resolved) *resolved=j->id;
    if (preview) return GL_ADMITTED;""")
    edit(c,"enum gl_verdict v = a->commit","""enum gl_verdict v = j->id!=job ?
        pl_commit_origin(a->sink,j,job,id,proof) : a->commit""")
    decl="uint32_t ad_origin(struct admission *a,uint32_t session,uint32_t job,uint32_t id,const uint8_t *proof)"
    edit("admission.h","#endif",decl+";\n#endif")
    with (src/c).open("a") as f:
        f.write("\n"+decl+"""
{
    uint32_t origin=0;
    return evaluate(a,session,job,id,proof,true,&origin)==GL_ADMITTED ? origin : 0;
}
""")
    edit("proof_ledger.c","""    if (!ad_preview(&h->host,session,job,id,proof)) return GL_BUSY;
    const struct ad_job *j=&h->host.jobs[job%AD_JOBS];
    if (job>AD_JOBS || j->pool!=h->pool.pool || h->pool.generations[job%AD_JOBS]!=job ||""","""    uint32_t origin=ad_origin(&h->host,session,job,id,proof);
    if (!origin || origin>job || job>AD_JOBS) return GL_BUSY;
    const struct ad_job *j=&h->host.jobs[origin%AD_JOBS];
    if (j->pool!=h->pool.pool || h->pool.generations[origin%AD_JOBS]!=origin ||""")
