/* Assert all four known PWM channels at 100%, failing on any ioctl error. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define PWM_SET_PERIOD 0x40044101
#define PWM_SET_DUTY   0x40044102
#define PWM_ENABLE     0x40044103

int main(void)
{
    for (int i = 1; i <= 4; ++i) {
        char path[32];
        snprintf(path, sizeof(path), "/dev/pwm%d", i);
        int fd = open(path, O_RDWR | O_CLOEXEC);
        if (fd < 0) return 1;
        int period = 40000, duty = 40000, enabled = 1;
        /* The original custom-pwmctl passes integer values as ioctl args. */
        int ok = ioctl(fd, PWM_SET_PERIOD, period) == 0 &&
                 ioctl(fd, PWM_SET_DUTY, duty) == 0 &&
                 ioctl(fd, PWM_ENABLE, enabled) == 0;
        if (close(fd) || !ok) return 1;
    }
    return 0;
}
