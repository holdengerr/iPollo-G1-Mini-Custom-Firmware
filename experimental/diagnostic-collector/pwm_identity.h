/* Stock gpio-pwm.ko names from .LC13 and .LC14, distinct ABI roles.
 * Match a registered character number and class object before device I/O. */
#include <stdbool.h>
#include <sys/sysmacros.h>
#include <string.h>
static unsigned pwm_major(FILE *f) {
    char line[128],name[96],extra;
    unsigned found=0,n;
    if (!fgets(line,sizeof line,f) || strcmp(line,"Character devices:\n")) return 0;
    while (fgets(line,sizeof line,f)) {
        if (!strcmp(line,"Block devices:\n")) return found;
        if (!strchr(line,'\n')) return 0;
        if (sscanf(line,"%u %95s %c",&n,name,&extra)==2 && !strcmp(name,"pwm")) {
            if (found || !n || n>4095) return 0;
            found=n;
        }
    }
    return 0;
}
static bool channel(const struct stat *s,unsigned number,unsigned index) {
    return number && index<4 && S_ISCHR(s->st_mode) && s->st_uid==0 &&
           !(s->st_mode&0022) && major(s->st_rdev)==number && minor(s->st_rdev)==index;
}
static bool same_node(const struct stat *a,const struct stat *b) {
    return a->st_dev==b->st_dev && a->st_ino==b->st_ino && a->st_rdev==b->st_rdev;
}
static bool route(const char *path,unsigned index,struct stat *node) {
    FILE *f=fopen("/proc/devices","re");
    if (!f) return false;
    unsigned number=pwm_major(f);
    if (fclose(f) || lstat(path,node) || !channel(node,number,index)) return false;
    char dev[64],cls[64];
    snprintf(dev,sizeof dev,"/sys/dev/char/%u:%u",number,index);
    snprintf(cls,sizeof cls,"/sys/class/gpio-pwms/pwm%u",index+1);
    struct stat a,b;
    return !stat(dev,&a) && S_ISDIR(a.st_mode) && !stat(cls,&b) && same_node(&a,&b);
}
