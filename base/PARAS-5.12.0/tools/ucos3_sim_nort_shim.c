/* SPDX-License-Identifier: LicenseRef-PARAS */
/**
 * @file ucos3_sim_nort_shim.c
 * @brief Build: gcc -shared -fPIC -O2 tools/ucos3_sim_nort_shim.c -o libnort.so -ldl
 * Use:   LD_PRELOAD=./libnort.so ./build/UCOS3/PVAServerDemo ...
 */
/**
 * @brief TEST ONLY: lets the uC/OS-III POSIX simulator start in a container
 *        that forbids real-time scheduling.
 *
 * Reports RLIMIT_RTPRIO as unlimited and makes new threads inherit the normal
 * policy instead of SCHED_RR. Task switching is still done by the port's
 * semaphores; only host-level RT priority is lost.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <pthread.h>
#include <sys/resource.h>
int getrlimit(__rlimit_resource_t r, struct rlimit *l) {
    static int (*real)(__rlimit_resource_t, struct rlimit*);
    if(!real) real = dlsym(RTLD_NEXT, "getrlimit");
    int rc = real(r, l);
    if(rc == 0 && r == RLIMIT_RTPRIO) l->rlim_cur = l->rlim_max = RLIM_INFINITY;
    return rc;
}
int pthread_attr_setinheritsched(pthread_attr_t *a, int s) {
    static int (*real)(pthread_attr_t*, int);
    if(!real) real = dlsym(RTLD_NEXT, "pthread_attr_setinheritsched");
    (void)s; return real(a, PTHREAD_INHERIT_SCHED);
}
