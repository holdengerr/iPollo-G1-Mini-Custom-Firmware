#include "debug_child.h"
#include <assert.h>
#include <string.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <signal.h>

static uint64_t stamp(void) {
    struct timespec t;
    assert(!clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
int main(int argc,char **argv) {
    assert(argc==6);
    int master=atoi(argv[4]);
    assert(master>=3 && !fcntl(master,F_SETFD,FD_CLOEXEC));
    int expire=atoi(argv[5]);
    if (expire==2) {
        assert(!prctl(PR_SET_CHILD_SUBREAPER,1,0,0,0));
        pid_t owner=fork();
        assert(owner>=0);
        if (owner) {
            int status;
            assert(waitpid(owner,&status,0)==owner && WIFEXITED(status) && WEXITSTATUS(status)==0);
            uint64_t limit=stamp()+700000000;
            pid_t exited;
            do {
                exited=waitpid(-1,&status,WNOHANG);
                if (!exited) usleep(1000);
            } while (!exited && stamp()<limit);
            assert(exited>1 && WIFEXITED(status) && WEXITSTATUS(status)==4);
            assert(waitpid(-1,&status,0)>1 && WIFEXITED(status) && !WEXITSTATUS(status));
            puts("Parent loss detected despite inherited open socket");
            return 0;
        }
    }
    struct debug_child d={0};
    if (!strcmp(argv[2],"rolling")) {
        int directory=open(".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        assert(directory>=3);
        if (expire==3) {
            assert(!debug_roll_spawn(&d,directory,argv[1],argv[3],3000,stamp()+800000000));
            assert(!d.pid && d.failed);
            close(directory);
            return 0;
        }
        assert(debug_roll_spawn(&d,directory,argv[1],argv[3],expire==1?1000:3000,stamp()+800000000));
        close(directory);
    } else assert(debug_spawn(&d,argv[1],argv[2],argv[3],expire==1?1000:3000,stamp()+800000000));
    int r;
    while (!(r=debug_check(&d))) usleep(1000);
    assert(r==1 && d.ready);
    const char sample[]="ISL Vcore out 00001060 / 1000 \r\n";
    assert(write(master,sample,sizeof sample-1)==sizeof sample-1);
    usleep(50000);
    if (expire==2) {
        pid_t holder=fork();
        assert(holder>=0);
        if (!holder) sleep(1);
        _exit(0);
    }
    if (expire) {
        while (debug_check(&d)==1) usleep(1000);
        assert(d.failed);
        usleep(150000);
    }
    uint64_t by=stamp()+1000000000;
    do {
        r=debug_retire(&d,by);
        if (!d.reaped) usleep(1000);
    } while (!d.reaped && stamp()<by);
    assert(d.reaped && d.fd==-1 && (expire ? r==-1 && !d.closed : r==1 && d.closed));
    assert(debug_check(&d)==-1);
    assert(WIFEXITED(d.status));
    printf("pid=%ld exit=%d\n",(long)d.pid,WEXITSTATUS(d.status));
    puts(expire ? "Unexpected receiver deadline rejected and reaped" : "Receiver armed, stopped and reaped");
}
