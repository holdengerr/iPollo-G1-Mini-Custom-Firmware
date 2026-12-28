/* Called only for a second verifier match. The proof's tagged job has
 * already passed ad_current and verification. This sibling cannot itself
 * authorize a proof, extend a deadline, or replace the credited identity. */
static bool pending_refresh(const struct admission *a,const struct ad_job *j,
                            const struct ad_job *next)
{
    return !next->started && next->id==a->link.issued &&
           next==&a->jobs[next->id%AD_JOBS] &&
           a->link.issued-a->link.started==1 && j->id<=a->link.started &&
           next->session==j->session && next->pool==j->pool &&
           next->epoch==j->epoch && next->assignment==j->assignment &&
           next->height==j->height && next->difficulty==j->difficulty &&
           next->deadline_ms==j->deadline_ms && gl_inner(next->work,GL_WORK) &&
           !memcmp(next->work+4,j->work+4,238) &&
           !((next->work[244]^j->work[244])&0x30u);
}
