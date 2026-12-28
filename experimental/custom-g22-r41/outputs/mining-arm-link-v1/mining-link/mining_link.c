#define _GNU_SOURCE
#include "mining_link.h"
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static bool same_uart(struct bridge_pin pin) {
    struct stat64 st;
    return pin.fs && pin.ino && !lstat64("/dev/ttyS1",&st) && S_ISCHR(st.st_mode) &&
           st.st_rdev==makedev(4,65) && st.st_dev==pin.fs && st.st_ino==pin.ino;
}

bool mining_prepare(struct mining_link *m,struct linked_parent *parent) {
    if (!m || m->failed || m->prepared) return false;
    m->failed=true;
    if (!parent || !parent->source.external.valid || !parent->health.read ||
        parent->watch.observe!=parent_health_observe || parent->source.executable<0 ||
        !parent->watch.trip || !parent->watch.protect || !parent->released ||
        !m->link.sd_history || m->link.parent_cooling_fd<3 ||
        m->native.guard || m->native.owner || m->native.tty) return false;
    m->tty=(struct bridge_pin){parent->source.tty_fs,parent->source.tty_ino};
    if (!same_uart(m->tty) || !linked_bridge_prepare(parent,&m->link,&m->native)) return false;
    m->native.tty=makedev(4,65);
    m->prepared=true;
    m->failed=false;
    return true;
}

static enum link_result trip(struct mining_link *m,struct device *v) {
    if (m) m->failed=true;
    if (v && v->owner && v->owner->pid==getpid() && !v->owner->tripped)
        owner_trip(v->owner);
    return LINK_FAIL;
}

bool mining_child(struct mining_link *m,struct device *v) {
    if (!m || !v || !m->prepared || m->failed || m->child ||
        !worker_link_child(&m->link,&m->guard,&v->pulse)) {
        trip(m,v);
        return false;
    }
    m->child=true;
    return true;
}

/* The private offer socket is distinct from the credentialled custody socket.
 * A successful bind still needs the parent grant and device_step acquisition. */
enum link_result mining_arm(struct mining_link *m,struct device *v,int offer,uint64_t until_ns) {
    if (!m || !v || !m->child || m->failed || m->attempted || offer<3 ||
        offer==m->link.fd[1] || !v->owner || v->owner->pid!=getpid() ||
        v->pulse!=&m->link.writer || !v->source || !v->record || !v->continuity ||
        !v->send || !v->released || !v->rail_guard || !v->command_grant ||
        v->io.acquire || !pulse_publish(v->pulse)) return trip(m,v);
    if (!m->limit) {
        m->offer=offer;
        m->limit=until_ns;
    }
    if (!until_ns || offer!=m->offer || until_ns!=m->limit) return trip(m,v);
    if (!m->ready) {
        enum link_result rc=linked_ready(offer,true,until_ns);
        if (rc!=LINK_DONE) return rc==LINK_WAIT ? rc : trip(m,v);
        m->ready=true;
    }
    struct uart_admission ad;
    enum link_result rc=linked_offer(offer,false,until_ns,&ad);
    if (rc!=LINK_DONE) return rc==LINK_WAIT ? rc : trip(m,v);
    m->attempted=true;
    if (!same_uart(m->tty) || !m->native.bridge.ino ||
        m->native.claim || m->native.drop) return trip(m,v);
    m->native.guard=&m->guard;
    m->native.owner=v->owner;
    if (!linked_worker_arm(&m->link,v,&m->io,&m->native,ad)) return trip(m,v);
    return LINK_DONE;
}
