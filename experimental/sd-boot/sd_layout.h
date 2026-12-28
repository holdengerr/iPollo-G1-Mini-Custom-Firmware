/* Only the specified SD layout is accepted. No mounts, block reads or writes. */
#ifndef G1_SD_LAYOUT_H
#define G1_SD_LAYOUT_H
#include <linux/loop.h>
#include <sys/ioctl.h>
#include <sys/sysmacros.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <linux/magic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <inttypes.h>
#include <fcntl.h>
#include <unistd.h>

static bool g1_sd_exact(const char *path,const char *expected,size_t length)
{
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if (fd<0) return false;
    char text[64];
    ssize_t n=read(fd,text,sizeof text);
    return !close(fd) && length<sizeof text && n==(ssize_t)length &&
        !memcmp(text,expected,length);
}
static bool g1_sd_num(const char *path,uint64_t number)
{
    char text[32];
    int n=snprintf(text,sizeof text,"%" PRIu64 "\n",number);
    return n>0 && (size_t)n<sizeof text && g1_sd_exact(path,text,(size_t)n);
}
static bool g1_sd_same(const char *path,const struct stat *s)
{
    struct stat t;
    return !stat(path,&t) && t.st_dev==s->st_dev && t.st_ino==s->st_ino;
}

#define G1_SD_PART "/sys/class/block/mmcblk0p2"
#define G1_SD_LOOP "/sys/class/block/loop0/loop"
static bool g1_sd_cmdline(char *line,const char *expected)
{
    if (!line || !expected || !*expected || strpbrk(line,"\x22\x27")) return false;
    char *state=NULL;
    unsigned roots=0;
    for (char *p=strtok_r(line," \t\n",&state);p;p=strtok_r(NULL," \t\n",&state)) {
        if (!strcmp(p,"--")) break;
        if (!strncmp(p,"root=",5)) {
            if (strncmp(p,"root=PARTUUID=",14) || strcmp(p+14,expected)) return false;
            roots++;
        }
    }
    return roots==1;
}
static bool g1_sd_option(const char *s,const char *want)
{
    size_t n=strlen(want);
    for (;;) {
        if (!strncmp(s,want,n) && (!s[n] || s[n]==',')) return true;
        s=strchr(s,',');
        if (!s) return false;
        s++;
    }
}
static bool g1_sd_mounts(FILE *f)
{
    unsigned rom=0,upper=0,root=0;
    char line[4096],src[128],path[256],type[48],opts[2048];
    while (fgets(line,sizeof line,f)) {
        if (!strchr(line,'\n') ||
            sscanf(line,"%127s %255s %47s %2047s",src,path,type,opts)!=4 ||
            strstr(src,"mtd") || !strcmp(type,"jffs2")) return false;
        if (!strcmp(path,"/rom")) {
            if (++rom!=1 || strcmp(type,"squashfs") || !g1_sd_option(opts,"ro")) return false;
        } else if (!strcmp(path,"/overlay")) {
            if (++upper!=1 || strcmp(type,"ext4") || strcmp(src,"/dev/loop0") ||
                !g1_sd_option(opts,"rw")) return false;
        } else if (!strcmp(path,"/")) {
            if (++root!=1 || !g1_sd_option(opts,"rw") || g1_sd_option(opts,"ro") || strcmp(type,"overlay") || !g1_sd_option(opts,"lowerdir=/") ||
                !g1_sd_option(opts,"upperdir=/overlay/upper") ||
                !g1_sd_option(opts,"workdir=/overlay/work")) return false;
        } else if (!strncmp(path,"/rom/",5) || !strncmp(path,"/overlay/",9) ||
                   !strcmp(path,"/usr") || !strncmp(path,"/usr/",5)) return false;
    }
    return !ferror(f) && root==1 && upper==1 && rom==1;
}
/* Pinned MBR partition 2 on mmcblk0, loop0 on the same partition.
 * Opens loop0 read-only for status ioctl, no sector reads. Never use this to authenticate image contents. */
static inline bool g1_sd_layout(const char *partuuid,uint32_t start_sector,
                                uint32_t sectors,uint64_t squash_bytes)
{
    struct stat rom,upper,card,start,ref;
    struct statfs fs;
    char line[2048];
    if (!start_sector || !squash_bytes || squash_bytes>=(uint64_t)sectors*512) return false;
    uint64_t offset=(squash_bytes+65535)&~UINT64_C(65535);
    if (offset/512>=sectors) return false;
    FILE *cmd=fopen("/proc/cmdline","re");
    if (!cmd) return false;
    bool read_ok=fgets(line,sizeof line,cmd) && strchr(line,'\n') &&
        fgetc(cmd)==EOF && !ferror(cmd) && g1_sd_cmdline(line,partuuid);
    if (fclose(cmd) || !read_ok || !g1_sd_num(G1_SD_PART "/start",start_sector) ||
        !g1_sd_num(G1_SD_PART "/size",sectors) || !g1_sd_exact(G1_SD_PART "/dev","179:2\n",6) ||
        stat(G1_SD_PART,&ref) || !g1_sd_same("/sys/dev/block/179:2",&ref) ||
        lstat("/dev/mmcblk0p2",&card) || !S_ISBLK(card.st_mode) ||
        card.st_rdev!=makedev(179,2) || stat("/rom",&rom) || rom.st_dev!=card.st_rdev ||
        statfs("/rom",&fs) || (unsigned long)fs.f_type!=SQUASHFS_MAGIC ||
        stat("/overlay",&upper) || upper.st_dev!=makedev(7,0) ||
        statfs("/overlay",&fs) || (unsigned long)fs.f_type!=EXT4_SUPER_MAGIC ||
        lstat("/overlay/upper",&start) || !S_ISDIR(start.st_mode) || start.st_dev!=upper.st_dev ||
        lstat("/overlay/work",&start) || !S_ISDIR(start.st_mode) || start.st_dev!=upper.st_dev ||
        !g1_sd_exact(G1_SD_LOOP "/backing_file","/mmcblk0p2\n",sizeof("/mmcblk0p2\n")-1))
        return false;
    if (!g1_sd_num(G1_SD_LOOP "/offset",offset) ||
        !g1_sd_num("/sys/class/block/loop0/size",sectors-offset/512)) return false;
    int fd=open("/dev/loop0",O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
    if (fd<0) return false;
    struct loop_info64 info={0};
    bool bound=!fstat(fd,&ref) && S_ISBLK(ref.st_mode) &&
        ref.st_rdev==upper.st_dev && !ioctl(fd,LOOP_GET_STATUS64,&info) &&
        info.lo_number==0 && info.lo_rdevice==card.st_rdev &&
        info.lo_offset==offset && (!info.lo_sizelimit || info.lo_sizelimit==(uint64_t)sectors*512-offset);
    if (close(fd) || !bound) return false;
    FILE *f=fopen("/proc/self/mounts","re");
    if (!f) return false;
    bool ok=g1_sd_mounts(f);
    return !fclose(f) && ok;
}
#undef G1_SD_PART
#undef G1_SD_LOOP
#endif
