/* Local files only, fixture root and UID confined to this test. */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "cooling_feedback.h"
#include "pwm_identity.h"
#include <assert.h>

static void put(const char *name,const void *p,size_t n)
{
    int fd=open(name,O_CREAT|O_TRUNC|O_WRONLY,0600);
    assert(fd>=0 && write(fd,p,n)==(ssize_t)n && !close(fd));
}
static void publish(time_t t,int first)
{
    char b[128];
    int n=snprintf(b,sizeof b,"%lld %d 4600 4775 4500 180 184 191 180\n",(long long)t,first);
    put("tmp/new",b,(size_t)n);
    assert(!rename("tmp/new","tmp/custom-fan-rpm.txt"));
}

int main(void)
{
    char list[]="Character devices:\n  1 mem\n245 pwm\n\nBlock devices:\n246 pwm\n";
    FILE *devices=fmemopen(list,sizeof list-1,"r");
    assert(devices && pwm_major(devices)==245 && !fclose(devices));
    struct stat node={.st_mode=S_IFCHR|0600,.st_rdev=makedev(245,1),.st_ino=10};
    assert(channel(&node,245,1) && !channel(&node,246,1) && !channel(&node,245,2));
    struct stat changed_node=node;
    changed_node.st_ino++;
    assert(!same_node(&node,&changed_node));
    node.st_mode=S_IFLNK|0600;
    assert(!channel(&node,245,1));
    assert(!route("/nonexistent-g1-fixture",0,&node));
    puts("Dynamic PWM registration, wrong minor and replacement checks passed");
    struct g1_tach s={.boot=7};
    assert(!mkdir("var",0700) && !mkdir("var/run",0700));
    put("var/run/g1-tach.pid","42\n",3);
    static const char statline[]="42 (custom-fantach) S 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 99 20 21\n";
    assert(!mkdir("proc",0700) && !mkdir("proc/42",0700) && !mkdir("tmp",0700));
    put("proc/42/cmdline",argv_bytes,sizeof argv_bytes);
    put("proc/42/stat",statline,sizeof statline-1);
    assert(!symlink(exe,"proc/42/exe"));
    int root=open(".",O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    uid_t uid=getuid();
    time_t t=time(NULL);
    assert(root>=0 && t>15);
    assert(!mkdir("sys",0700) && !mkdir("sys/class",0700) && !mkdir("sys/class/gpio",0700));
    assert(!mkdir("proc/42/fd",0700) && !mkdir("proc/42/fdinfo",0700));
    const unsigned gpios[]={17,16,21,20};
    const char ro[]="pos:\t1\nflags:\t0100000\n";
    const char rw[]="pos:\t1\nflags:\t0100002\n";
    for (unsigned i=0;i<4;i++) {
        char path[64],file[80],fdpath[64];
        snprintf(path,sizeof path,"sys/class/gpio/gpio%u",gpios[i]);
        assert(!mkdir(path,0700));
        snprintf(file,sizeof file,"%s/value",path);
        put(file,"1",1);
        snprintf(fdpath,sizeof fdpath,"proc/42/fd/%u",i+4);
        assert(!link(file,fdpath));
        snprintf(fdpath,sizeof fdpath,"proc/42/fdinfo/%u",i+4);
        put(fdpath,ro,sizeof ro-1);
    }
    publish(t-3,4500);
    assert(sample(root,uid,&s) && !s.floor && s.pid==42 && s.birth==99);
    assert(sample(root,uid,&s) && !s.floor);
    publish(t-2,4500);
    assert(sample(root,uid,&s) && !s.floor);
    publish(t-1,4500);
    assert(sample(root,uid,&s) && s.floor && s.rpm[3]==4500);
    assert(s.bound && s.inputs[0]==4 && s.inputs[3]==7);
    put("proc/42/fdinfo/5",rw,sizeof rw-1);
    assert(!sample(root,uid,&s));
    put("proc/42/fdinfo/5",ro,sizeof ro-1);
    assert(!link("proc/42/fd/4","proc/42/fd/8"));
    assert(!sample(root,uid,&s));
    assert(!unlink("proc/42/fd/8") && !unlink("proc/42/fd/5"));
    assert(!sample(root,uid,&s));
    assert(!link("sys/class/gpio/gpio16/value","proc/42/fd/5"));
    assert(sample(root,uid,&s));
    puts("Four input routes, writable descriptor, duplicate and missing checks passed");
    put("var/run/g1-tach.pid","43\n",3);
    assert(!sample(root,uid,&s));
    put("var/run/g1-tach.pid","42\n",3);
    char changed[sizeof statline];
    memcpy(changed,statline,sizeof changed);
    *strstr(changed,"99 ")='8';
    put("proc/42/stat",changed,sizeof changed-1);
    assert(!sample(root,uid,&s));
    put("proc/42/stat",statline,sizeof statline-1);
    publish(t,0);
    assert(!sample(root,uid,&s));
    assert(!mkdir("proc/45",0700));
    const char owner[]="/usr/bin/g1-cooling";
    const char line[]="45 (g1-cooling) S 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 123 20\n";
    put("proc/45/cmdline",owner,sizeof owner);
    put("proc/45/stat",line,sizeof line-1);
    assert(!symlink(owner,"proc/45/exe"));
    uint64_t birth=0;
    assert(cooling_generation(root,uid,45,&birth) && birth==123);
    birth=122;
    assert(!cooling_generation(root,uid,45,&birth));
    birth=123;
    const char reader[]="/usr/bin/g1-cooling\0--status";
    put("proc/45/cmdline",reader,sizeof reader);
    assert(!cooling_generation(root,uid,45,&birth));
    puts("Cooling owner PID reuse and status caller excluded");
    assert(!mkdir("etc",0700) && !mkdir("etc/init.d",0700));
    assert(!mkdir("usr",0700) && !mkdir("usr/bin",0700));
    assert(!legacy_inhibited(root,uid));
    for (unsigned i=0;i<sizeof inhibited/sizeof inhibited[0];i++)
        put(inhibited[i][0],inhibited[i][1],strlen(inhibited[i][1]));
    assert(legacy_inhibited(root,uid));
    const char *paths[]={"usr/bin/g1-railmon","usr/bin/custom-mcu-read"};
    for (unsigned i=0;i<2;i++) {
        assert(!chmod(paths[i],0755) && !legacy_inhibited(root,uid));
        assert(!chmod(paths[i],0644) && legacy_inhibited(root,uid));
        put(paths[i],"changed",7);
        assert(!legacy_inhibited(root,uid));
        const char stub[]="#!/bin/sh\nexit 1\n";
        put(paths[i],stub,sizeof stub-1);
        assert(legacy_inhibited(root,uid));
    }
    puts("Both legacy bridge helpers checked for restored bytes and execute bits");
    put("usr/bin/g1m-miner-supervisor","changed",7);
    assert(!legacy_inhibited(root,uid));
    puts("Effective launch path check detects missing and restored supervisor");
    assert(!close(root));
    int fd=open("lock",O_RDWR|O_CREAT|O_EXCL,0600);
    assert(fd>=0 && !history(fd,true));
    assert(save_history(fd,TACH_LOSS|4) && !close(fd));
    fd=open("lock",O_RDWR);
    assert(fd>=0 && history(fd,false)==(RESTARTED|TACH_LOSS|4));
    assert(!ftruncate(fd,3) && history(fd,false)==(RESTARTED|HISTORY_ERROR));
    assert(!close(fd));
    struct g1_tach q={.floor=150,.checked=250};
    assert(after_request(&q,0,100,149,251));
    assert(!after_request(&q,0,100,150,251)); /* same bin */
    assert(!after_request(&q,0,100,151,251)); /* old sample */
    assert(!after_request(&q,4,100,149,251)); /* partial apply */
    assert(!after_request(&q,0,100,149,1251));
    assert(!after_request(&q,0,150,149,251));
    q.checked=12150;
    assert(!after_request(&q,0,100,149,12150));
    puts("Post-request ordering, failed channel and stale feedback checks passed");
    puts("Tach publication floor, PID, birth, zero and interrupted restart record passed");
}
