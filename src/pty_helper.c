#define _GNU_SOURCE
#include <pty.h>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static volatile sig_atomic_t stopping=0;
static void stop_signal(int sig) {(void)sig;stopping=1;}
static int write_all(int fd,const unsigned char *s,size_t n) {
    while(n && !stopping) {ssize_t k=write(fd,s,n);if(k<0 && errno==EINTR)continue;if(k<=0)return 0;s+=k;n-=(size_t)k;}return n==0;
}
static void stop_jobs(int master,pid_t child,int sig) {
    pid_t fg=tcgetpgrp(master);if(fg>1 && fg!=child)kill(-fg,sig);kill(-child,sig);
}
int main(int argc,char **argv) {
    const char *shell=NULL,*cwd=NULL;int program=0,argument_start=argc;
    for(int i=1;i<argc;) {
        if(!strcmp(argv[i],"--")){argument_start=i+1;break;}
        if(i+1>=argc)return 2;
        if(!strcmp(argv[i],"--shell") || !strcmp(argv[i],"--program")){if(shell)return 2;program=!strcmp(argv[i],"--program");shell=argv[i+1];}
        else if(!strcmp(argv[i],"--cwd"))cwd=argv[i+1];else return 2;i+=2;
    }
    if(argc-argument_start>128)return 2;
    if(!shell || shell[0]!='/' || !cwd || cwd[0]!='/') {fprintf(stderr,"Invalid terminal parameters.\n");return 2;}
    const pid_t parent=getppid();prctl(PR_SET_PDEATHSIG,SIGHUP);if(getppid()!=parent)return 1;
    signal(SIGPIPE,SIG_IGN);signal(SIGHUP,stop_signal);signal(SIGTERM,stop_signal);signal(SIGINT,stop_signal);
    struct winsize size={24,80,0,0};int master=-1;
    const pid_t child=forkpty(&master,NULL,NULL,&size);
    if(child<0) {fprintf(stderr,"Cannot open terminal PTY: %s\n",strerror(errno));return 1;}
    if(!child) {
        signal(SIGPIPE,SIG_DFL);signal(SIGHUP,SIG_DFL);signal(SIGTERM,SIG_DFL);signal(SIGINT,SIG_DFL);
        if(chdir(cwd)) {dprintf(2,"Cannot enter project folder: %s\n",strerror(errno));_exit(126);}
        setenv("TERM","xterm-256color",1);setenv("COLORTERM","truecolor",1);
        unsetenv("COLUMNS");unsetenv("LINES");const char *name=strrchr(shell,'/');
        if(program){char *args[130];int n=0;args[n++]=(char*)shell;for(int i=argument_start;i<argc;++i)args[n++]=argv[i];args[n]=NULL;execv(shell,args);}
        else execl(shell,name?name+1:shell,"-i",(char*)NULL);
        dprintf(2,"Cannot start shell: %s\n",strerror(errno));_exit(127);
    }
    fcntl(master,F_SETFL,fcntl(master,F_GETFL)|O_NONBLOCK);
    unsigned char buffer[131072],pending[1048576];size_t used=0,queued=0;int status=0,done=0;
    while(!stopping) {
        struct pollfd fds[2]={{STDIN_FILENO,POLLIN,0},{master,(short)(POLLIN|(queued?POLLOUT:0)),0}};
        int ready=poll(fds,2,100);if(ready<0 && errno!=EINTR)break;
        if(fds[1].revents&(POLLIN|POLLHUP|POLLERR)) {
            unsigned char out[32768];ssize_t n=read(master,out,sizeof(out));
            if(n>0) {if(!write_all(STDOUT_FILENO,out,(size_t)n))break;}else if(n==0 || (n<0 && errno!=EINTR && errno!=EAGAIN))break;
        }
        if(queued && (fds[1].revents&POLLOUT)) {ssize_t n=write(master,pending,queued);if(n>0){memmove(pending,pending+n,queued-(size_t)n);queued-=(size_t)n;}else if(n<0 && errno!=EINTR && errno!=EAGAIN)break;}
        if(fds[0].revents&(POLLIN|POLLHUP|POLLERR)) {
            ssize_t n=read(STDIN_FILENO,buffer+used,sizeof(buffer)-used);
            if(n<=0)break;used+=(size_t)n;
            while(used>=5) {
                uint32_t len=((uint32_t)buffer[1]<<24)|((uint32_t)buffer[2]<<16)|((uint32_t)buffer[3]<<8)|buffer[4];
                if(len>65536) {stopping=1;break;}if(used<5+len)break;
                if(buffer[0]==1) {if(queued+len>sizeof(pending)){stopping=1;break;}memcpy(pending+queued,buffer+5,len);queued+=len;}
                else if(buffer[0]==2 && len==4) {
                    unsigned rows=((unsigned)buffer[5]<<8)|buffer[6],cols=((unsigned)buffer[7]<<8)|buffer[8];
                    if(rows>=2 && rows<=120 && cols>=10 && cols<=300) {struct winsize next={(unsigned short)rows,(unsigned short)cols,0,0};ioctl(master,TIOCSWINSZ,&next);}
                }else if(buffer[0]==3 && !len)stopping=1;else {stopping=1;break;}
                memmove(buffer,buffer+5+len,used-5-len);used-=5+len;
            }
        }
        if(waitpid(child,&status,WNOHANG)==child) {done=1;/* Drain PTY bytes still buffered. */
            fcntl(master,F_SETFL,fcntl(master,F_GETFL)|O_NONBLOCK);unsigned char out[32768];ssize_t n;
            while((n=read(master,out,sizeof(out)))>0)if(!write_all(STDOUT_FILENO,out,(size_t)n))break;
            break;
        }
    }
    if(!done) {
        stop_jobs(master,child,SIGHUP);
        for(int i=0;i<20;i++) {if(waitpid(child,&status,WNOHANG)==child) {done=1;break;}struct timespec pause={0,10000000};nanosleep(&pause,NULL);}
        if(!done) {stop_jobs(master,child,SIGKILL);while(waitpid(child,&status,0)<0 && errno==EINTR){};}
    }
    close(master);return WIFEXITED(status)?WEXITSTATUS(status):128+(WIFSIGNALED(status)?WTERMSIG(status):0);
}
