#define _GNU_SOURCE
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <errno.h>
extern char **environ;
int main(int argc,char **argv){
    if(argc<2)return 2;
    pid_t pid;int status;struct rusage usage;struct timespec a,b;
    clock_gettime(CLOCK_MONOTONIC,&a);
    int err=posix_spawnp(&pid,argv[1],NULL,NULL,argv+1,environ);
    if(err){fprintf(stderr,"spawn: %d\n",err);return 127;}
    while(wait4(pid,&status,0,&usage)<0){if(errno!=EINTR)return 126;}
    clock_gettime(CLOCK_MONOTONIC,&b);
    double ms=(b.tv_sec-a.tv_sec)*1000.0+(b.tv_nsec-a.tv_nsec)/1000000.0;
    /* Child stderr may end without a newline. Start a separate record. */
    fprintf(stderr,"\nBENCH %.6f %ld\n",ms,usage.ru_maxrss);
    return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
}
