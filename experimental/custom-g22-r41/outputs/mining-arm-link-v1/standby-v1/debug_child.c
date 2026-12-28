#define _GNU_SOURCE
#include "debug_child.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static uint64_t now_ns(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC,&t) || t.tv_sec<0) return 0;
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}

static bool launch(struct debug_child *d,const char *exe,const char *stage,
                 const char *boot,unsigned window,uint64_t arm_by,bool rolling,int directory) {
    uint64_t now=now_ns();
    if (!d || d->owner || !exe || *exe!='/' || !stage || !boot || !now ||
        window<1000 || window>120000 || arm_by<=now ||
        arm_by-now >= (uint64_t)window*1000000) return false;
    *d=(struct debug_child){.rolling=rolling,.owner=getpid(),.fd=-1,.failed=true,.arm_by=arm_by,
                             .end=now+(uint64_t)window*1000000};
    int pair[2];
    if (socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0,pair)) return false;
    int log=-1;
    if (rolling) {
        struct stat st;
        if (directory<3 || fstat(directory,&st) || !S_ISDIR(st.st_mode) ||
            st.st_uid!=geteuid() || (st.st_mode&07777)!=0700 ||
            (log=openat(directory,"rolling.log",O_WRONLY|O_CLOEXEC|O_NOFOLLOW|O_CREAT|O_EXCL,0600))<3) {
            if (log>=0) close(log);
            close(pair[0]); close(pair[1]);
            return false;
        }
    }
    posix_spawn_file_actions_t actions;
    bool init=!posix_spawn_file_actions_init(&actions);
    char ms[16];
    snprintf(ms,sizeof ms,"%u",window);
    char *args[]={(char *)exe,(char *)stage,(char *)boot,ms,rolling?"rolling":"supervised",NULL};
    char *env[]={"LC_ALL=C",NULL};
    pid_t child;
    bool ok=init && pair[0]>=3 && pair[1]>3 &&
        (!rolling || (!posix_spawn_file_actions_adddup2(&actions,log,2) &&
                      !posix_spawn_file_actions_addclose(&actions,log))) &&
        !posix_spawn_file_actions_addclose(&actions,pair[0]) &&
        !posix_spawn_file_actions_adddup2(&actions,pair[1],3) &&
        !posix_spawn_file_actions_addclose(&actions,pair[1]) &&
        !posix_spawn(&child,exe,&actions,NULL,args,env);
    if (log>=0) close(log);
    if (init) posix_spawn_file_actions_destroy(&actions);
    close(pair[1]);
    if (!ok) { close(pair[0]); return false; }
    d->pid=child;
    d->fd=pair[0];
    d->failed=false;
    return true;
}

bool debug_spawn(struct debug_child *d,const char *exe,const char *stage,
                 const char *boot,unsigned window,uint64_t arm_by) {
    return launch(d,exe,stage,boot,window,arm_by,false,-1);
}
bool debug_roll_spawn(struct debug_child *d,int directory,const char *exe,const char *boot,
                      unsigned window,uint64_t arm_by) {
    return launch(d,exe,"/tmp/ttyS2-debug-raw.bin",boot,window,arm_by,true,directory);
}

static int fail(struct debug_child *d) { d->failed=true; return -1; }

/* Only the armed rolling receiver can send B. Leave a following C for
 * retirement, even if the receiver exited before the parent ran. */
static void warning(struct debug_child *d) {
    if (!d->rolling || !d->ready || d->reaped || d->fd<3) return;
    char c;
    if (recv(d->fd,&c,1,MSG_DONTWAIT|MSG_TRUNC|MSG_PEEK)==1 && c=='B') {
        d->startup_seen=true;
        d->failed=true;
        (void)recv(d->fd,&c,1,MSG_DONTWAIT|MSG_TRUNC);
    }
}
static int observe(struct debug_child *d) {
    pid_t r=waitpid(d->pid,&d->status,WNOHANG);
    if (r==0) return 0;
    if (r<0 && errno==EINTR) return 0;
    if (r!=d->pid) { d->pid=0; close(d->fd); d->fd=-1; return fail(d); }
    warning(d);
    d->reaped=true;
    char c;
    d->closed=recv(d->fd,&c,1,MSG_DONTWAIT|MSG_TRUNC)==1 && c=='C';
    close(d->fd);
    d->fd=-1;
    if (!d->ready || !d->stopping || !d->closed ||
        !WIFEXITED(d->status) || WEXITSTATUS(d->status)!=0) return fail(d);
    return d->failed ? -1 : 1;
}

int debug_check(struct debug_child *d) {
    if (!d || d->owner!=getpid() || d->pid<=1 || d->reaped) return -1;
    warning(d);
    if (d->failed || d->stopping) return -1;
    uint64_t now=now_ns();
    if (!now || now>=d->end || (!d->ready && now>=d->arm_by) || observe(d)) return fail(d);
    if (!d->ready) {
        char c;
        ssize_t n=recv(d->fd,&c,1,MSG_DONTWAIT|MSG_TRUNC);
        if (n<0 && (errno==EAGAIN || errno==EWOULDBLOCK)) return 0;
        now=now_ns();
        if (n!=1 || c!='R' || !now || now>=d->arm_by) return fail(d);
        d->ready=true;
    }
    struct pollfd p={d->fd,POLLIN,0};
    if (poll(&p,1,0)!=0) {
        warning(d);
        return fail(d);
    }
    return 1;
}

int debug_retire(struct debug_child *d,uint64_t by) {
    if (!d || d->owner!=getpid() || d->pid<=1) return -1;
    if (d->reaped) return d->failed ? -1 : 1;
    warning(d);
    uint64_t now=now_ns();
    if (!now || now>=by || (!d->stopping && now>=d->end) || (d->stopping && by!=d->reap_by)) d->failed=true;
    if (!d->stopping) {
        if (observe(d)) return -1;
        d->stopping=true;
        d->reap_by=by;
        if (d->rolling ? send(d->fd,"S",1,MSG_DONTWAIT|MSG_NOSIGNAL)!=1 : kill(d->pid,SIGTERM)) d->failed=true;
    }
    int result=observe(d);
    return d->failed ? -1 : result;
}
