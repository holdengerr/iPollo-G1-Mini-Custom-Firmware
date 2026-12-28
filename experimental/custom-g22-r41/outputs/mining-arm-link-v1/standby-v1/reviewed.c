#define _GNU_SOURCE
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include "owner.h"
#include "pool_settings.h"
#include <sys/stat.h>
#include <unistd.h>

/* Single writer. The reference must come from independent review, never
 * the web proposal. The owner borrows no buffers after this call. */
static bool distinct(const struct stat *a,const struct stat *b) {
    return a->st_dev!=b->st_dev || a->st_ino!=b->st_ino;
}
/* The owner runs the reactor in-process. Compare the actual Linux image
 * to both staged and approved files. Never execute either input. */
static struct bundle *capture_running(const char *stage,const char *proposals,
                                      const char *approval,struct bytes refs[PARTS]) {
    int fd=open("/proc/self/exe",O_RDONLY|O_CLOEXEC);
    if (fd<0) return NULL;
    struct stat st;
    unsigned char *image=NULL;
    if (!fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_size>0 && st.st_size<=1024*1024)
        image=malloc((size_t)st.st_size);
    bool ok=image && read(fd,image,(size_t)st.st_size)==st.st_size;
    struct bundle *result=NULL;
    if (!close(fd) && ok) {
        refs[HOST]=(struct bytes){image,(size_t)st.st_size};
        result=bundle_capture_from(stage,proposals,approval,refs);
    }
    free(image);
    return result;
}
bool owner_bind_reviewed(struct owner *o,uint64_t epoch,uint64_t transition,
                         const char *stage,const char *proposals,const char *approval,const struct bytes approved[PARTS]) {
    if (!o || !stage || !proposals || !approval || !approved || o->pid!=getpid() ||
        o->dir<0 || o->file<0 || o->bound || o->reactor || o->delivered) return false;
    const struct power *p=&o->power;
    if (p->state!=STANDBY || p->restart || p->fault || p->epoch!=epoch ||
        p->transition!=transition || p->observed<=p->entered || !p->valid_until) return false;
    uint64_t now=o->clock_ms(o->context);
    if (now<p->last || now>=p->valid_until) return false;
    struct stat home,images,pool;
    if (fstat(o->dir,&home) || stat(stage,&images) || stat(proposals,&pool) ||
        !distinct(&home,&images) || !distinct(&home,&pool) || !distinct(&images,&pool)) return false;
    int dir=open(approval,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
    if (dir<0) return false;
    struct stat private,st;
    bool ok=!fstat(dir,&private) && private.st_uid==geteuid() && (private.st_mode&07777)==0700 &&
        distinct(&private,&home) && distinct(&private,&images) && distinct(&private,&pool);
    int fd=ok?openat(dir,"pool.approved",O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC):-1;
    ok=close(dir)==0 && fd>=0;
    unsigned char buf[561];
    ok=ok && !fstat(fd,&st) && S_ISREG(st.st_mode) && st.st_uid==geteuid() &&
        st.st_nlink==1 && (st.st_mode&07777)==0400 && st.st_size>0 && st.st_size<=560 &&
        read(fd,buf,sizeof buf)==st.st_size;
    if (fd>=0 && close(fd)) ok=false;
    struct bundle *candidate=NULL;
    if (ok) {
        struct bytes refs[PARTS];
        memcpy(refs,approved,sizeof refs);
        refs[SETTINGS]=(struct bytes){buf,(size_t)st.st_size};
        candidate=capture_running(stage,proposals,approval,refs);
    }
    explicit_bzero(buf,sizeof buf);
    if (!candidate) return false;
    struct pool_settings settings;
    /* STOP in standby advances the transition, revokes old controls and
     * persists SAFE. It checks journal identity and freshness after fsync. */
    if (!pool_settings_read(bundle_get(candidate,SETTINGS),&settings) ||
        !owner_request(o,epoch,transition,STOP,o->clock_ms(o->context),0)) {
        bundle_free(candidate);
        return false;
    }
    o->bound=candidate;
    o->reviewed=true;
    return true;
}
