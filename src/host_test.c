/* host_test.c - 本机（qemu-arm）冒烟：加载 m3_probe.so 并验证构造/导出符号 */
#include <stdio.h>
#include <dlfcn.h>

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: host_test <probe.so>\n");
        return 2;
    }
    void *h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        fprintf(stderr, "dlopen failed: %s\n", dlerror());
        return 1;
    }
    int (*marker)(void) = (int (*)(void))dlsym(h, "m3_probe_marker");
    if (!marker) {
        fprintf(stderr, "dlsym failed: %s\n", dlerror());
        return 1;
    }
    printf("marker=0x%x\n", marker());
    dlclose(h);
    return 0;
}
