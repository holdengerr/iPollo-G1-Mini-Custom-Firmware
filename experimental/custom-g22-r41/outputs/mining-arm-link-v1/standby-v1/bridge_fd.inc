/* Linux adapter admission. No data transfers, probing, reset or retries.
 * Select the MCU only on a newly opened description. External continuity
 * and parent scans remain mandatory, including after this selection. */
#define BRIDGE_NODE "/dev/i2c-0"
static bool adapter_fd_node_ok(const struct stat64 *s) {
    return S_ISCHR(s->st_mode) && s->st_rdev==makedev(89,0) && s->st_nlink==1 &&
           !s->st_uid && !s->st_gid && (s->st_mode&07777)==0600 &&
           s->st_dev && s->st_ino;
}
static bool adapter_fd_adapter_path(struct stat64 *s) {
    struct stat64 d;
    return !lstat64("/dev",&d) && S_ISDIR(d.st_mode) && !d.st_uid && !d.st_gid &&
           !(d.st_mode&0022) && !lstat64(BRIDGE_NODE,s) && adapter_fd_node_ok(s) &&
           s->st_dev==d.st_dev;
}
static bool provision_lock(void) {
    struct stat64 d,s,f;
    if (lock_path(&s)) return true;
    if (lstat64(G1_LOCK_DIR,&d) || !S_ISDIR(d.st_mode) ||
        d.st_uid!=LOCK_UID || d.st_gid!=LOCK_GID ||
        ((d.st_mode&07777)!=01777 && (d.st_mode&07777)!=0700) ||
        !lstat64(LOCK_FILE,&s) || errno!=ENOENT) return false;
    int fd=open64(LOCK_FILE,O_RDWR|O_NOFOLLOW|O_CLOEXEC|O_CREAT|O_EXCL,0600);
    if (fd<0) return false;
    bool ok=!fstat64(fd,&f) && lock_path(&s) && f.st_ino==s.st_ino && f.st_dev==s.st_dev;
    return !close(fd) && ok;
}
bool linux_bridge_prepare(struct bridge_pin *pin) {
    struct stat64 a,b;
    if (!pin || pin->fs || pin->ino || !adapter_fd_adapter_path(&a) || !provision_lock() ||
        !adapter_fd_adapter_path(&b) || a.st_dev!=b.st_dev || a.st_ino!=b.st_ino) return false;
    *pin=(struct bridge_pin){a.st_dev,a.st_ino};
    return true;
}
static bool adapter_fd_bridge_current(const struct linux_io *l) {
    struct bridge_pin p=l->p.bridge;
    if (!p.ino) return true; /* External provider has its own validation. */
    struct stat64 s,f;
    int fd=l->bus;
    return fd>3 && fd!=l->lock && fd!=l->fd && fd!=l->p.guard->channel &&
        fcntl(fd,F_GETFD)==FD_CLOEXEC && (fcntl(fd,F_GETFL)&O_ACCMODE)==O_RDWR &&
        !fstat64(fd,&f) && adapter_fd_node_ok(&f) && f.st_dev==p.fs && f.st_ino==p.ino &&
        adapter_fd_adapter_path(&s) && s.st_dev==p.fs && s.st_ino==p.ino;
}
static bool adapter_fd_grant_live(const struct linux_io *l) {
    struct timespec ts;
    const struct uart_guard *g=l->p.guard;
    if (!g->claimed || g->failed || g->retired || !lock_current(l) ||
        clock_gettime(CLOCK_MONOTONIC,&ts) || ts.tv_sec<0 ||
        (uint64_t)ts.tv_sec>(UINT64_MAX-999999999)/1000000000) return false;
    uint64_t now=(uint64_t)ts.tv_sec*1000000000+ts.tv_nsec;
    return now && now<g->grant_end && g->grant_end-now<=10000000 &&
           now<g->admission.until_ns;
}
static bool adapter_fd_bridge_claim(struct linux_io *l) {
    struct bridge_pin p=l->p.bridge;
    if (!p.ino) return l->p.claim(l->p.ctx,l->generation,l->session,&l->bus);
    struct stat64 s;
    if (l->bus!=-1 || !adapter_fd_adapter_path(&s) || s.st_dev!=p.fs || s.st_ino!=p.ino ||
        !adapter_fd_grant_live(l)) return false;
    l->bus=open64(BRIDGE_NODE,O_RDWR|O_NOFOLLOW|O_CLOEXEC|O_NOCTTY);
    if (l->bus>=0 && l->bus<=3) {
        int low=l->bus;
        l->bus=fcntl(low,F_DUPFD_CLOEXEC,4);
        if (close(low)) return false;
    }
    /* I2C_SLAVE, never I2C_SLAVE_FORCE. A failure latches in acquire. */
    return adapter_fd_bridge_current(l) && adapter_fd_grant_live(l) && ioctl(l->bus,0x0703,0x7eUL)==0 &&
           adapter_fd_bridge_current(l) && adapter_fd_grant_live(l);
}
static bool adapter_fd_bridge_drop(struct linux_io *l,int *bus) {
    if (!l->p.bridge.ino) return l->p.drop(l->p.ctx,bus);
    if (*bus!=l->bus || !adapter_fd_bridge_current(l) || !lock_current(l)) return false;
    int fd=*bus;
    *bus=-1;
    return close(fd)==0;
}
