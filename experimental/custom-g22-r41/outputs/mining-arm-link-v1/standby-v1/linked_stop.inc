/* Disposable paired startup. Only device observations and protection are
 * synthetic. The owner timeline is virtual. The supervisor, progress and
 * authenticated transport always run against the real monotonic clock. */
static struct worker_link startup_link;
static struct debug_child receiver;
static bool expire_capture;
#include <signal.h>
static int rendezvous[2];
static bool joined,joined_release;
static struct linux_providers cold_provider;
static int observed_bus=-1;
static int pinned_dir;
static const char *journal_path;
static struct start_snapshot journal_start;
bool __real_uart_guard_consume(struct uart_guard *);
bool __real_uart_guard_request(struct uart_guard *,dev_t,int,int);
bool __real_uart_guard_retire(struct uart_guard *,uint64_t,uint64_t,uint32_t);
static unsigned parent_trips,authorized;
static uint64_t test_lease;
bool __real_pulse_publish(const struct pulse_writer *);
int __real_uart_guard_grant(struct uart_guard *);
bool __wrap_pulse_publish(const struct pulse_writer *writer) {
    guard_time=true;
    bool ok=__real_pulse_publish(writer);
    guard_time=false;
    return ok;
}
static uint64_t test_ns(void) {
    struct timespec t;
    assert(!__real_clock_gettime(CLOCK_MONOTONIC,&t));
    return (uint64_t)t.tv_sec*1000000000+t.tv_nsec;
}
enum g1_tach_result __wrap_g1_tach_poll(struct g1_tach *t) {
    t->checked=test_ns()/1000000;
    if (t->epoch<2) { ++t->epoch; return GT_PRIMING; }
    if (!t->floor) {
        t->floor=t->checked-1080;
        t->previous=t->checked-5;
    }
    t->epoch=3;
    return GT_READY;
}
static void prime_fixture(struct parent_health *h) {
    *h=(struct parent_health){.boot=1,.owner=2,.reference=3,
        .tach={.boot=1,.pid=7,.birth=1,.rpm={4500,4525,4550,4600}}};
    for (int i=0;i<2;i++) {
        assert(parent_tach_step(h)==GT_PRIMING);
        usleep(6000);
    }
    assert(parent_tach_step(h)==GT_READY);
}
bool __wrap_paired_check(void *ctx,pid_t child,int uart,int bus,struct bridge_pin pin) {
    struct g1_custody *scan=ctx;
    assert(child>1 && pin.ino==11 && pin.fs==5 && authorized<5);
    if (!authorized || authorized==4) assert(uart==-1 && bus==-1);
    else {
        if (authorized==1) observed_bus=bus;
        assert(bus>3 && bus!=123456 && bus==observed_bus);
        if (authorized==1) assert(uart==-1);
        else assert(uart>3);
    }
    ++authorized;
    if (expire_capture && authorized==2) receiver.end=test_ns();
    ++scan->checks;
    return true;
}
static uint64_t test_board(void *ctx,const struct uart_admission *ad,
                            enum bridge_stage stage,int bus,int uart,struct tg_sample *x) {
    (void)ctx;
    assert(ad->session==FIRST_ID && ad->generation==23 && ad->epoch==journal_start.epoch);
    assert(bus==(stage==CLAIMING || stage==DROPPED?-1:observed_bus));
    assert(stage==OPENING_UART || stage==OWNED ? uart>3 : uart==-1);
    uint64_t now=test_ns()/1000000;
    *x=(struct tg_sample){.reference=3,.session=FIRST_ID,.bound_ms=20,
        .frame={.boot=1,.owner=2,.now=now,.thermal=now,.watchdog=now,.sensor1=0x1550,
                .flags=SV_GUARDS,.free_kib=11000,.mailbox_idle=true}};
    return test_ns()+20000000;
}
static bool test_protect(void *ctx,uint64_t old,uint64_t next) {
    assert(ctx && old==test_lease && old>test_ns());
    test_lease=next;
    return true;
}
static bool test_trip(void *ctx) { assert(ctx); ++parent_trips; return true; }
static bool no_fd(void *ctx,pid_t child,int file) {
    (void)ctx; (void)child; (void)file;
    return false;
}
static uint64_t observed_release(void *ctx,pid_t child,const struct uart_admission *ad) {
    assert(ctx && child>1 && joined_release && authorized==5 && ad->session==FIRST_ID);
    return test_ns();
}
/* Only the fixture waits here, before the simulated board lease starts. */
static void exchange_start(int fd,bool parent,struct uart_admission *a,uint64_t end) {
    for (;;) {
        enum link_result r=a ? linked_offer(fd,parent,end,a) : linked_ready(fd,!parent,end);
        if (r==LINK_DONE) return;
        assert(r==LINK_WAIT);
        struct pollfd f={fd,(parent==!!a)?POLLOUT:POLLIN,0};
        assert(poll(&f,1,1)>=0);
    }
}
#include <stdlib.h>
/* Native transfer-stop uses the actual rolling collector on a disposable PTY.
 * ARM emulation and injected expiry retain the protocol peer. */
static struct linked_parent selected;

static void prepare_capture(void) {
    const char *exe=getenv("TEST_PTY_ROLL");
    if (exe) {
        int dir=open(".",O_DIRECTORY|O_CLOEXEC|O_RDONLY);
        assert(dir>=3);
        const char *boot=getenv("TEST_PTY_BOOT");
        assert(linked_select_capture(&selected,&receiver,CAPTURE_ROLLING,
            exe,boot,NULL,dir,6000,test_ns()+1000000000));
        struct debug_child other={0};
        assert(!linked_select_capture(&selected,&other,CAPTURE_JOURNAL,
            exe,boot,"/unused",-1,6000,test_ns()+1000000000) && !other.owner);
        assert(!close(dir));
        int ready;
        while (!(ready=debug_check(&receiver))) usleep(1000);
        assert(ready==1);
        int master=atoi(getenv("TEST_PTY_MASTER"));
        assert(master>=3 && write(master,"test",4)==4 && !close(master));
        return;
    }
    int pair[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair));
    pid_t pid=fork();
    assert(pid>=0);
    if (!pid) {
        close(pair[0]);
        sigset_t mask;
        int sig;
        sigemptyset(&mask);
        sigaddset(&mask,SIGTERM);
        assert(!sigprocmask(SIG_BLOCK,&mask,NULL));
        alarm(8);
        assert(send(pair[1],"R",1,MSG_NOSIGNAL)==1);
        assert(!sigwait(&mask,&sig) && sig==SIGTERM);
        assert(send(pair[1],"C",1,MSG_NOSIGNAL)==1);
        _exit(0);
    }
    close(pair[1]);
    selected.capture=&receiver;
    receiver=(struct debug_child){.pid=pid,.fd=pair[0],.owner=getpid(),
        .arm_by=test_ns()+1000000000,.end=test_ns()+6000000000};
    int r;
    while (!(r=debug_check(&receiver))) usleep(1000);
    assert(r==1);
}
static int paired_stop_parent(pid_t child) {
    guard_time=true;
    close(rendezvous[1]);
    uint64_t end=test_ns()+1000000000;
    exchange_start(rendezvous[0],true,NULL,end);
    struct uart_admission ad;
    struct linked_parent b={
        .capture=selected.capture,
        .journal_dir=pinned_dir,.journal_path=journal_path,
        .health=selected.health,
        .source={.executable=7,.tty_ino=1,.external={NULL,no_fd}},
        .pin=selected.pin,.released=observed_release,.watch={parent_health_observe,test_protect,test_trip}};
    assert(!b.health.read);
    assert(!linked_admission(&b,23,FIRST_ID,test_ns()+1000000000,&ad));
    assert(!b.approved.session && !b.start.sequence);
    b.health.read=test_board;
    b.watch.protect=NULL;
    assert(!linked_admission(&b,23,FIRST_ID,test_ns()+1000000000,&ad));
    b.watch.protect=test_protect;
    b.watch.trip=NULL;
    assert(!linked_admission(&b,23,FIRST_ID,test_ns()+1000000000,&ad));
    b.watch.trip=test_trip;
    assert(linked_admission(&b,23,FIRST_ID,test_ns()+1000000000,&ad));
    journal_start=b.start;
    /* Reviewed configuration adds a second durable SAFE before START. */
    assert(journal_start.transition==5 && journal_start.sequence==5 && !journal_start.highest);
    exchange_start(rendezvous[0],true,&ad,end);
    test_lease=test_ns()+20000000;
    bool ok=linked_parent_run(&b,&startup_link,child,ad,test_lease,ad.until_ns);
    if (joined_release) {
        assert(ok && authorized==5 && b.parent.guard.retired && !parent_trips);
    } else assert(!ok && authorized==1 && parent_trips==1 && b.parent.guard.granted &&
           !b.parent.guard.step && b.parent.guard.failed && b.parent.trip_accepted);
    int status;
    pid_t reaped=waitpid(child,&status,0);
    assert(reaped==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
    if (joined_release) {
        uint64_t by=test_ns()+1000000000;
        int r;
        assert(b.parent.capture_lost==expire_capture);
        if (expire_capture) assert(receiver.failed && b.parent.capture_loss_step==1);
        do {
            r=debug_retire(&receiver,by);
            if (!receiver.reaped) usleep(1000);
        } while (!receiver.reaped && test_ns()<by);
        assert(r==(expire_capture?-1:1) && receiver.closed && receiver.reaped);
    }
    struct start_snapshot after;
    assert(!owner_start_current(pinned_dir,journal_path,&journal_start));
    assert(!owner_start_snapshot(pinned_dir,journal_path,&after) && !close(pinned_dir));
    assert(!close(startup_link.fd[0]) && !close(rendezvous[0]));
    assert(worker_link_release(&startup_link,&b.health,reaped,&ad));
    assert(!startup_link.slot && !b.health.pulse);
    return 0;
}
