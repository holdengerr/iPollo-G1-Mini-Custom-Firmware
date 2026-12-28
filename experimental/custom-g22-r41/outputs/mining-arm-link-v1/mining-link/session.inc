/* Session namespace for one miner. The retained issuer floor covers older
 * and archived runs, including empty sessions. Never initialize it here.
 * Each reserved name permanently consumes its ID even on a torn write. */
static bool session_hex(const char *s,uint32_t *out) {
    uint32_t n=0;
    for (unsigned i=0;i<8;++i) {
        unsigned char c=s[i];
        if (c>='0' && c<='9') n=n*16u+c-'0';
        else if (c>='a' && c<='f') n=n*16u+c-'a'+10u;
        else return false;
    }
    *out=n;
    return true;
}

static bool next_session(int dir,uint32_t *out) {
    int fd=openat(dir,"session.floor",READ_FLAGS);
    if (fd<0) return false;
    struct stat st;
    char text[10];
    uint32_t high=0;
    bool ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && !st.st_uid &&
        st.st_nlink==1 && (st.st_mode&07777)==0400 && st.st_size==9 &&
        read(fd,text,sizeof text)==9 && text[8]=='\n' && session_hex(text,&high) &&
        (high==0xa5000000u || restart_tag(high));
    if (close(fd) || !ok) return false;
    int copy=openat(dir,".",READ_FLAGS|O_DIRECTORY);
    if (copy<0) return false;
    DIR *runs=fdopendir(copy);
    if (!runs) { close(copy); return false; }
    for (;;) {
        errno=0;
        struct dirent *entry=readdir(runs);
        if (!entry) { ok=!errno; break; }
        const char *name=entry->d_name;
        if (strncmp(name,"reserved-",9)) continue;
        uint32_t id;
        if (strlen(name)!=17 || !session_hex(name+9,&id) || !restart_tag(id) ||
            fstatat(dir,name,&st,AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode) ||
            st.st_uid || st.st_nlink!=1 || (st.st_mode&07777)!=0600) {
            ok=false;
            break;
        }
        if (id>high) high=id;
    }
    if (closedir(runs) || !ok || !restart_tag(high+1u)) return false;
    *out=high+1u;
    return true;
}

/* Re-read under exclusion. A stale candidate is a failed admission.
 * Never substitute a new tag for one already bound to a request. */
static bool consume_session(int dir,uint32_t id,const char uuid[37]) {
    uint32_t current;
    if (flock(dir,LOCK_EX|LOCK_NB) || !next_session(dir,&current) || current!=id)
        return false;
    char name[48];
    int n=snprintf(name,sizeof name,"reserved-%08" PRIx32,id);
    if (n<=0 || (size_t)n>=sizeof name) return false;
    int fd=openat(dir,name,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC|O_NOFOLLOW,0600);
    if (fd<0) return false;
    bool ok=write(fd,uuid,36)==36 && !fsync(fd) && !fsync(dir);
    return !close(fd) && ok;
}
