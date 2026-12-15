/* SPDX-License-Identifier: MIT
 * Argon matrix keypad -> standard Linux virtual keyboard (US console layout).
 * Grab only the named matrix keypad, never the lid, power or other devices.
 */
#include <linux/input.h>
#include <linux/uinput.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <glob.h>
#include <errno.h>
#include <stdlib.h>

static volatile sig_atomic_t running = 1;
static int keyboard = -1, source = -1;
static int mode = 2, pending = -1, index_in_group;
static int capital_next = 1;
static char last_state[32];
static void publish(void) {
    char state[32];
    snprintf(state,sizeof state,"%s\n",mode==0?"abc":mode==1?"ABC":mode==2?"123":"Abc");
    if (!strcmp(state,last_state)) return;
    FILE *f=fopen("/run/minimal-keypad.mode.tmp","w");
    if (!f) return;
    int ok=fputs(state,f)>=0;
    if (fclose(f)==0 && ok && rename("/run/minimal-keypad.mode.tmp","/run/minimal-keypad.mode")==0) strcpy(last_state,state);
}
static volatile sig_atomic_t requested_mode = -1;
static long long deadline;
static const char *groups[] = {" 0", "1.,!?@:/_-+\"'()=\\;#$%&*<>[]{}|`~^", "abc2", "def3", "ghi4", "jkl5", "mno6", "pqrs7", "tuv8", "wxyz9"};
static const int letters[] = {KEY_A,KEY_B,KEY_C,KEY_D,KEY_E,KEY_F,KEY_G,KEY_H,KEY_I,KEY_J,KEY_K,KEY_L,KEY_M,KEY_N,KEY_O,KEY_P,KEY_Q,KEY_R,KEY_S,KEY_T,KEY_U,KEY_V,KEY_W,KEY_X,KEY_Y,KEY_Z};
static const int digits[] = {KEY_0,KEY_1,KEY_2,KEY_3,KEY_4,KEY_5,KEY_6,KEY_7,KEY_8,KEY_9};
static void stop(int sig) { (void)sig; running=0; }
/* The menu can select a mode without restarting the input bridge. */
static void request_mode(int sig) { requested_mode = sig == SIGUSR1 ? 2 : 0; }
static void apply_mode(void) {
    if(requested_mode>=0) { mode=requested_mode; requested_mode=-1; pending=-1; capital_next=1; }
}
static long long now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return (long long)ts.tv_sec*1000+ts.tv_nsec/1000000; }
static int event(int type,int code,int value) {
    struct input_event ev={0}; ev.type=type; ev.code=code; ev.value=value;
    if (write(keyboard,&ev,sizeof ev)!=(ssize_t)sizeof ev) { running=0; return -1; }
    return 0;
}
static void key(int code,int modifier) {
    if (modifier) event(EV_KEY,modifier,1);
    event(EV_KEY,code,1); event(EV_SYN,SYN_REPORT,0);
    event(EV_KEY,code,0); if (modifier) event(EV_KEY,modifier,0); event(EV_SYN,SYN_REPORT,0);
}
static int translate(char c,int *mod) {
    const char *plain="`-=[]\\;',./"; const char *shift="~_+{}|:\"<>?";
    const int codes[]={KEY_GRAVE,KEY_MINUS,KEY_EQUAL,KEY_LEFTBRACE,KEY_RIGHTBRACE,KEY_BACKSLASH,KEY_SEMICOLON,KEY_APOSTROPHE,KEY_COMMA,KEY_DOT,KEY_SLASH};
    const char *p, *symbols="!@#$%^&*()";
    *mod=0;
    if(c>='a'&&c<='z') return letters[c-'a'];
    if(c>='A'&&c<='Z') { *mod=KEY_LEFTSHIFT; return letters[c-'A']; }
    if(c>='0'&&c<='9') return digits[c-'0'];
    if(c==' ') return KEY_SPACE;
    if((p=strchr(symbols,c)) && c) { *mod=KEY_LEFTSHIFT; return digits[(p-symbols+1)%10]; }
    if((p=strchr(plain,c)) && c) return codes[p-plain];
    if((p=strchr(shift,c)) && c) { *mod=KEY_LEFTSHIFT; return codes[p-shift]; }
    return -1;
}
static void emit_char(char c) { int mod,code=translate(c,&mod); if(code>=0) key(code,mod); }
static void commit(void) {
    if(pending<0) return;
    char c=groups[pending][index_in_group];
    if((mode==1 || (mode==3 && capital_next)) && c>='a'&&c<='z') { c=(char)(c-'a'+'A'); capital_next=0; }
    emit_char(c); pending=-1;
}
static void pressed(unsigned code) {
    int digit=-1;
    for(int i=0;i<10;i++) if(code==(unsigned)digits[i]) digit=i;
    if(digit>=0) {
        if(mode==2) { commit(); key(digits[digit],0); return; }
        long long t=now_ms();
        if(pending==digit && t<deadline) index_in_group=(index_in_group+1)%(int)strlen(groups[digit]);
        else { commit(); pending=digit; index_in_group=0; }
        deadline=t+700; return;
    }
    commit();
    switch(code) {
    case KEY_NUMERIC_POUND: mode=(mode+1)%4; capital_next=1; break;
    case KEY_NUMERIC_STAR: emit_char('*'); break;
    case 0x2b8: key(KEY_TAB,0); break; /* Argon soft left */
    case 0x2b9: key(KEY_ESC,0); break; /* Argon soft right */
    case KEY_PICKUP_PHONE: key(KEY_C,KEY_LEFTCTRL); break;
    case KEY_ENTER: case KEY_LEFT: case KEY_RIGHT: case KEY_UP: case KEY_DOWN: case KEY_BACKSPACE: key((int)code,0); break;
    default: break;
    }
}
static int find_keypad(void) {
    glob_t paths={0}; int fd=-1;
    if(glob("/dev/input/event*",0,NULL,&paths)) return -1;
    for(size_t i=0;i<paths.gl_pathc;i++) {
        char name[128]={0};
        fd=open(paths.gl_pathv[i],O_RDONLY|O_CLOEXEC|O_NONBLOCK);
        if(fd>=0 && ioctl(fd,EVIOCGNAME(sizeof name),name)>=0 && !strcmp(name,"keypad")) break;
        if(fd>=0) close(fd);
        fd=-1;
    }
    globfree(&paths); return fd;
}
static int setup(void) {
    struct uinput_setup us={0};
    keyboard=open("/dev/uinput",O_WRONLY|O_CLOEXEC);
    if(keyboard<0) return -1;
    if(ioctl(keyboard,UI_SET_EVBIT,EV_KEY)<0 || ioctl(keyboard,UI_SET_EVBIT,EV_SYN)<0) return -1;
    for(int i=1;i<=KEY_SPACE;i++) if(ioctl(keyboard,UI_SET_KEYBIT,i)<0) return -1;
    for(int i=KEY_UP;i<=KEY_DOWN;i++) if(ioctl(keyboard,UI_SET_KEYBIT,i)<0) return -1;
    us.id.bustype=BUS_VIRTUAL; us.id.vendor=1; us.id.product=1; strcpy(us.name,"Bananarchy minimal keyboard");
    return ioctl(keyboard,UI_DEV_SETUP,&us)<0 ? -1 : ioctl(keyboard,UI_DEV_CREATE);
}
int main(int argc,char **argv) {
    if(argc==2 && !strcmp(argv[1],"--self-test")) {
        int mod; for(int i=0;i<10;i++) for(const char *p=groups[i];*p;p++) if(translate(*p,&mod)<0) return 1;
        if(translate('A',&mod)!=KEY_A || mod!=KEY_LEFTSHIFT || mode!=2) return 1;
        pending=2; request_mode(SIGUSR2); apply_mode();
        if(mode!=0 || pending!=-1) return 1;
        request_mode(SIGUSR1); apply_mode();
        if(mode!=2 || requested_mode!=-1) return 1;
        pressed(KEY_NUMERIC_POUND); if(mode!=3 || !capital_next) return 1;
        pressed(KEY_NUMERIC_POUND); if(mode!=0) return 1;
        pressed(KEY_NUMERIC_POUND); if(mode!=1) return 1;
        pressed(KEY_NUMERIC_POUND); return mode==2 ? 0:1;
    }
    umask(022);
    signal(SIGINT,stop); signal(SIGTERM,stop);
    signal(SIGUSR1,request_mode); signal(SIGUSR2,request_mode);
    source=find_keypad();
    if(source<0 || setup()<0 || ioctl(source,EVIOCGRAB,1)<0) { perror("minimal-keypad setup"); goto fail; }
    /* Let input handlers attach before processing the first key. */
    usleep(200000);
    while(running) {
        apply_mode(); publish();
        struct pollfd p={.fd=source,.events=POLLIN};
        long long left=deadline-now_ms();
        int timeout=pending<0 ? 250 : left>0 ? (int)left : 0;
        int n=poll(&p,1,timeout);
        if(n<0) { if(errno==EINTR) continue; goto fail; }
        apply_mode();
        if(!n) { commit(); continue; }
        if(p.revents&(POLLERR|POLLHUP|POLLNVAL)) goto fail;
        struct input_event ev;
        while(read(source,&ev,sizeof ev)==sizeof ev) if(ev.type==EV_KEY && ev.value==1) { apply_mode(); pressed(ev.code); }
        if(pending>=0 && now_ms()>=deadline) commit();
    }
    unlink("/run/minimal-keypad.mode");
    close(source); ioctl(keyboard,UI_DEV_DESTROY); close(keyboard); return 0;
fail:
    unlink("/run/minimal-keypad.mode");
    if(source>=0) close(source);
    if(keyboard>=0) { ioctl(keyboard,UI_DEV_DESTROY); close(keyboard); }
    return 1;
}
