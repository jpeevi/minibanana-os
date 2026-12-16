/* SPDX-License-Identifier: MIT
 * Small Linux VT UI. No shell interpolation of user input and no GUI stack.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <grp.h>
#include <sys/prctl.h>
#include <linux/kd.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/random.h>
#include <sys/wait.h>
#include <sys/utsname.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define COUNT(a) ((int)(sizeof(a)/sizeof((a)[0])))
#define OUTMAX 32768
#define UP 256
#define DOWN 257
#define LEFT 258
#define RIGHT 259
#define BACK 260
#define HOME 261
#define OK 262
#define TICK 263
#define END 264
#define POWER 265
#define LID_CLOSE 266
#define LID_OPEN 267
#define IDLE_SLEEP 268
#define PASSMAX 33
#define HASHMAX 128
static struct termios saved;
static int raw, rows=40, cols=30, icons, font_changed, gohome, ended;
static volatile sig_atomic_t stopping;
static int power_fd=-1, power_sync=1, lid_fd=-1, lid_closed, lid_mask, lid_previous, lid_caps, lid_sync=1;
static int dark, saved_brightness=-1, panel_blanked;
static const char *brightness_path="/sys/class/backlight/backlight/brightness";
static const char *max_brightness_path="/sys/class/backlight/backlight/max_brightness";
static const char *display_path="/root/.minibanana-display";
static const char *notes_path="/root/.minibanana-notes";
static const char *password_path="/root/.minibanana-lock";
static long long retry_at, last_activity;
static int dim_saved=-1, dim_attempted;
struct display_options { int dim, timeout, brightness; };
static struct display_options display_options={30,60,0};
static const int dim_choices[]={0,10,15,30,60}, timeout_choices[]={0,30,60,120,300}, brightness_choices[]={0,25,50,75,100};
static int local_console(void);
struct lock_options { int pin, cover, power, timeout; };
static struct lock_options lock_options={1,1,1,10};
static int capture(const char *const args[],const char *input,char *out,size_t len);
static long long power_down=-1;
static char modem[16]="UNKNOWN", wifi_signal[8]="--", sim_status[2][12]={"--V?","--V?"};
static char sim_header[32];
static char shown[128];
static unsigned char oldfont[65536], newfont[65536];
static struct console_font_op font;
static unsigned char menu_font_data[65536], compact_font_data[65536];
static struct console_font_op menu_font, compact_font;
static int compact_active, compact_ready;
static const char *statepath="/run/minimal-keypad.mode";
static const char *notifyfile="/run/minimal-notification";
static void stop(int sig) { (void)sig; stopping=1; }
static void readword(const char *path,char *buf,size_t n) {
    FILE *f=fopen(path,"r"); if (!f) return;
    if(fgets(buf,(int)n,f)) buf[strcspn(buf,"\r\n")]=0;
    fclose(f);
}
static void mode(int numeric) {
    pid_t p=fork(); if(!p) { int d=open("/dev/null",O_WRONLY); if(d>=0){dup2(d,2);close(d);} execlp("killall","killall",numeric?"-USR1":"-USR2","minimal-keypad",(char*)0); _exit(127); }
    if(p>0) while(waitpid(p,NULL,0)<0 && errno==EINTR) {}
}
/* Original 8x8 pixel designs, expanded to current font height. Use Linux's
 * direct-font Unicode region; retain original font for shell and exit. */
static const unsigned char glyphs[][8]={
 {0xc0,0xe0,0x60,0x30,0x18,0x0d,0x07,0x03}, /* phone */
 {0xff,0x81,0xc3,0xa5,0x99,0x81,0xff,0}, /* envelope */
 {0x7e,0x42,0x5a,0x5a,0x42,0x5a,0x7e,0}, /* contacts */
 {0x00,0x7e,0x81,0x3c,0x42,0x18,0x18,0}, /* wifi */
 {0x42,0xa5,0x99,0x18,0x18,0x18,0x3c,0}, /* antenna */
 {0x7c,0xfe,0x82,0xba,0xba,0xba,0xfe,0}, /* battery */
 {0x18,0x5a,0x7e,0xc3,0xc3,0x7e,0x5a,0x18}, /* settings */
 {0xff,0x81,0xa1,0x91,0xa1,0x8d,0x81,0xff}, /* terminal */
 {0x18,0x5a,0x99,0x99,0x81,0x42,0x3c,0}, /* power */
 {0x00,0x20,0x30,0x18,0x0c,0x18,0x30,0x20}, /* action */
 {0x00,0x01,0x03,0x86,0xcc,0x78,0x30,0x00}, /* accept */
 {0x00,0x81,0x42,0x24,0x18,0x24,0x42,0x81}, /* cancel */
 {0x18,0x3c,0x18,0x5a,0x5a,0x3c,0x18,0x18}, /* USB */
 {0xf8,0x8c,0x86,0xba,0x82,0xba,0x82,0xfe}, /* note */
 {0x3c,0x5a,0x99,0xff,0x99,0x99,0x5a,0x3c} /* globe */
};
/* Use the installed regular Terminus PSF, not a bundled font. Leave the
 * existing Unicode map intact (Latin ASCII indices match). */
static unsigned le32(const unsigned char *p) { return (unsigned)p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16|(unsigned)p[3]<<24; }
static int regular_font(struct console_font_op *f) {
    FILE *p=popen("gzip -dc /usr/share/consolefonts/ter-118n.psf.gz 2>/dev/null", "r");
    if(!p)return 0;
    unsigned char h[32], bits[64]; int ok=0;
    if(fread(h,1,sizeof h,p)==sizeof h && le32(h)==0x864ab572 && le32(h+8)==32) {
        unsigned count=le32(h+16), bytes=le32(h+20), height=le32(h+24), width=le32(h+28), pitch=(width+7)/8;
        if((count==256||count==512)&&width>=8&&width<=12&&height>=16&&height<=24&&bytes==pitch*height&&bytes<=sizeof bits) {
            memset(newfont,0,sizeof newfont); ok=1;
            for(unsigned i=0;i<count;i++) {if(fread(bits,1,bytes,p)!=bytes){ok=0;break;}memcpy(newfont+i*pitch*32,bits,bytes);}
            if(ok){f->width=width;f->height=height;f->charcount=count;}
        }
    }
    /* Drain the optional PSF Unicode table before waiting for gzip. */
    while(fread(bits,1,sizeof bits,p)>0){} if(pclose(p)!=0)ok=0;
    return ok;
}
static void add_icons(struct console_font_op *f) {
    unsigned pitch=(f->width+7)/8;
    for(int i=0;i<COUNT(glyphs);i++) { unsigned char *dst=newfont+(i+1)*pitch*32;memset(dst,0,pitch*32);unsigned offset=(f->height-8)/2, left=(f->width-8)/2;for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)if(glyphs[i][y]&(0x80u>>x))dst[(offset+y)*pitch+(left+x)/8]|=0x80u>>((left+x)%8); }
}
static void font_on(void) {
    if(font_changed || !isatty(1)) return;
    font=(struct console_font_op){.op=KD_FONT_OP_GET,.width=32,.height=32,.charcount=512,.data=oldfont};
    if(ioctl(1,KDFONTOP,&font)<0 || font.width<8 || font.width>32 || font.height<8 || font.height>32 || (font.charcount!=256 && font.charcount!=512)) return;
    struct console_font_op f=font; f.op=KD_FONT_OP_SET; f.data=newfont;
    if(regular_font(&f)) {
        f.charcount=font.charcount; /* preserve existing VT Unicode map size */
        add_icons(&f);
        if(ioctl(1,KDFONTOP,&f)==0){icons=font_changed=1;return;}
    }
    /* Unsupported larger font: retain original geometry and add icons. */
    f=font;f.op=KD_FONT_OP_SET;f.data=newfont;memcpy(newfont,oldfont,font.charcount*((font.width+7)/8)*32);
    add_icons(&f);if(ioctl(1,KDFONTOP,&f)==0) icons=font_changed=1;
}
static void font_off(void) { if(font_changed) { struct console_font_op f=font; f.op=KD_FONT_OP_SET; ioctl(1,KDFONTOP,&f); icons=font_changed=0; } }
/* Output-only font. The 12-pixel Terminus font may be PSF1 or PSF2.
 * Keep the exact menu font, including icons, for lock screens and return. */
static int load_compact_font(struct console_font_op *f) {
    FILE *p=popen("gzip -dc /usr/share/consolefonts/ter-112n.psf.gz 2>/dev/null", "r");
    if(!p)return 0;
    unsigned char h[32], bits[64]; unsigned count=0, height=0, width=0, bytes=0;
    if(fread(h,1,4,p)==4){
        if(h[0]==0x36&&h[1]==0x04){count=(h[2]&1)?512:256;height=h[3];width=8;bytes=height;}
        else if(le32(h)==0x864ab572&&fread(h+4,1,28,p)==28&&le32(h+8)==32){count=le32(h+16);bytes=le32(h+20);height=le32(h+24);width=le32(h+28);}
    }
    int ok=(count==256||count==512)&&width>=6&&width<=8&&height==12&&bytes==height;
    if(ok){
        memset(compact_font_data,0,sizeof compact_font_data);
        for(unsigned i=0;i<count;i++)if(fread(compact_font_data+i*32,1,bytes,p)!=bytes){ok=0;break;}
    }
    while(fread(bits,1,sizeof bits,p)>0){} if(pclose(p)!=0)ok=0;
    if(ok){f->width=width;f->height=height;f->charcount=count;f->data=compact_font_data;}
    return ok;
}
static void compact_on(void) {
    if(compact_active||!font_changed||!isatty(1))return;
    menu_font=(struct console_font_op){.op=KD_FONT_OP_GET,.width=32,.height=32,.charcount=512,.data=menu_font_data};
    if(ioctl(1,KDFONTOP,&menu_font)<0)return;
    if(!compact_ready){compact_font=menu_font;if(!load_compact_font(&compact_font))return;compact_ready=1;}
    /* Do not alter the existing Unicode map size. */
    if(menu_font.charcount!=256&&menu_font.charcount!=512)return;
    struct console_font_op f=compact_font;
    /* Output is ASCII only; the unused glyphs are zero-padded if needed. */
    f.charcount=menu_font.charcount;f.op=KD_FONT_OP_SET;
    if(ioctl(1,KDFONTOP,&f)==0)compact_active=1;
}
static void compact_off(void) {
    if(!compact_active)return;
    menu_font.op=KD_FONT_OP_SET;
    if(ioctl(1,KDFONTOP,&menu_font)==0)compact_active=0;
    else { /* Fail safely: do not continue into a menu with wrong geometry. */
        ended=1; stopping=1;
    }
}
/* One console cell per glyph, with an equally wide ASCII fallback. */
static void icon(char mark) {
    static const char marks[]="P@CW#B*S!>+xUNG";
    const char *p=strchr(marks,mark);
    int n=p&&*p?(int)(p-marks)+1:10;
    if(icons) printf("\xef\x80%c",0x80+n); /* U+F001..F00F */
    else putchar(marks[n-1]);
}
static void cooked(void) { if(raw) { tcsetattr(0,TCSAFLUSH,&saved); raw=0; } printf("\033[0m\033[?25h\033[2J\033[H"); fflush(stdout); }
static int enter_raw(void) {
    struct termios t; if(tcgetattr(0,&saved)<0) return -1; t=saved;
    t.c_lflag &= ~(ICANON|ECHO|ISIG|IEXTEN); t.c_iflag &= ~(IXON|ICRNL|INLCR|IGNCR); t.c_cc[VMIN]=0; t.c_cc[VTIME]=0;
    if(tcsetattr(0,TCSAFLUSH,&t)<0) return -1;
    raw=1; printf("\033%%G\033[?25l"); return 0;
}
static long long monotonic_ms(void) { struct timespec ts;clock_gettime(CLOCK_MONOTONIC,&ts);return (long long)ts.tv_sec*1000+ts.tv_nsec/1000000; }
static void wipe(void *p,size_t n) { volatile unsigned char *q=p;while(n--)*q++=0; }
static int write_number(const char *path,int value) {
    char b[32];int n=snprintf(b,sizeof b,"%d\n",value);int fd=open(path,O_WRONLY|O_CLOEXEC|O_TRUNC);if(fd<0)return 0;
    int ok=write(fd,b,(size_t)n)==n; if(close(fd)<0)ok=0;return ok;
}
static int read_brightness(void) {char b[32]="",*end;readword(brightness_path,b,sizeof b);long n=strtol(b,&end,10);return end!=b&&!*end&&n>=0&&n<=1000000?(int)n:-1;}
static int restore_dim(void) {
    if(dim_saved<0)return 1;
    if(!write_number(brightness_path,dim_saved))return 0;
    dim_saved=-1;return 1;
}
static void activity(void) {
    restore_dim();last_activity=monotonic_ms();dim_attempted=0;
}
static int choice_valid(int value,const int *values,int n) {
    for(int i=0;i<n;i++)if(value==values[i])return 1;
    return 0;
}
static int valid_display(struct display_options o) {
    return choice_valid(o.dim,dim_choices,COUNT(dim_choices))&&choice_valid(o.timeout,timeout_choices,COUNT(timeout_choices))&&choice_valid(o.brightness,brightness_choices,COUNT(brightness_choices));
}
/* Private, bounded records; never follow a symlink or read a special file. */
static int private_read(const char *path,char *buf,size_t cap) {
    int fd=open(path,O_RDONLY|O_NOFOLLOW|O_NONBLOCK|O_CLOEXEC);
    if(fd<0)return 0;
    struct stat st;int ok=fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==geteuid()&&!(st.st_mode&077)&&st.st_size>=0&&(size_t)st.st_size<cap;
    size_t used=0;
    while(ok&&used<(size_t)st.st_size){ssize_t n=read(fd,buf+used,(size_t)st.st_size-used);if(n<0&&errno==EINTR)continue;if(n<=0){ok=0;break;}used+=(size_t)n;}
    if(ok&&memchr(buf,0,used))ok=0;
    if(close(fd)<0)ok=0;
    buf[ok?used:0]=0;return ok;
}
static int private_write(const char *path,const char *buf) {
    char tmp[512];int n=snprintf(tmp,sizeof tmp,"%s.XXXXXX",path);
    if(n<0||(size_t)n>=sizeof tmp)return 0;
    int fd=mkstemp(tmp);if(fd<0)return 0;
    size_t len=strlen(buf),used=0;int ok=fchmod(fd,0600)==0;
    while(ok&&used<len){ssize_t w=write(fd,buf+used,len-used);if(w<0&&errno==EINTR)continue;if(w<=0){ok=0;break;}used+=(size_t)w;}
    if(ok)ok=fsync(fd)==0;
    if(close(fd)<0)ok=0;
    if(ok)ok=rename(tmp,path)==0;
    if(!ok)unlink(tmp);
    return ok;
}
static int apply_brightness(int percent) {
    if(!restore_dim())return 0;
    if(!percent)return 1;
    char b[32]="",*end;readword(max_brightness_path,b,sizeof b);long max=strtol(b,&end,10);
    if(end==b||*end||max<1||max>1000000)return 0;
    int level=(int)((max*percent+50)/100);return write_number(brightness_path,level>0?level:1);
}
static void load_display(void) {
    if(!local_console())return;
    char buf[80],extra;struct display_options o;
    if(private_read(display_path,buf,sizeof buf)&&sscanf(buf,"v1 %d %d %d %c",&o.dim,&o.timeout,&o.brightness,&extra)==3&&valid_display(o))display_options=o;
    apply_brightness(display_options.brightness);
}
static int save_display(struct display_options o) {
    char buf[80];if(!valid_display(o))return 0;
    snprintf(buf,sizeof buf,"v1 %d %d %d\n",o.dim,o.timeout,o.brightness);
    if(!private_write(display_path,buf))return 0;
    display_options=o;activity();return 1;
}
static int panel_blank(int blank) {
    /* The DRM fbdev emulation may reject powerdown; keep backlight zero
     * independently so console input cannot visibly wake a locked screen. */
#ifdef MINIMAL_TUI_TEST
    if(getenv("MINIMAL_TEST_BRIGHTNESS_FILE"))return 0;
#endif
    int fd=open("/dev/fb0",O_RDWR|O_CLOEXEC);if(fd<0)return 0;
    int ok=ioctl(fd,FBIOBLANK,blank?FB_BLANK_POWERDOWN:FB_BLANK_UNBLANK)==0;close(fd);return ok;
}
static int display_off(void) {
    if(dark)return 1;
    if(!restore_dim())return 0;
    int n=read_brightness();if(n<=0)return 0;
    saved_brightness=n;
    if(!write_number(brightness_path,0)){write_number(brightness_path,n);saved_brightness=-1;return 0;}
    panel_blanked=panel_blank(1);dark=1;return 1;
}
static int display_on(void) {
    if(!dark)return 1;
    if(panel_blanked){if(!panel_blank(0)){write_number(brightness_path,saved_brightness);return 0;}panel_blanked=0;}
    if(!write_number(brightness_path,saved_brightness))return 0;
    dark=0;saved_brightness=-1;return 1;
}
static void close_lid(void) {if(lid_fd>=0)close(lid_fd);lid_fd=-1;lid_sync=1;lid_caps=0;}
static int switch_mask(int fd) {
    unsigned char bits[(SW_MAX/8)+1]={0};if(ioctl(fd,EVIOCGSW(sizeof bits),bits)<0)return -1;
    return ((bits[SW_LID/8]>>(SW_LID%8))&1)|(((bits[SW_KEYPAD_SLIDE/8]>>(SW_KEYPAD_SLIDE%8))&1)<<1);
}
/* Argon has separate close and open endpoints. Linux SW_LID=1 means
 * closed, SW_KEYPAD_SLIDE=1 means keypad out. Prefer an asserted endpoint
 * over a stale opposite one; a simultaneous assertion is conservatively closed. */
static int cover_closed(int mask,int previous,int caps,int closed) {
    if(caps==1)return !!(mask&1);
    if(caps==2)return !(mask&2);
    int asserted=mask&~previous;
    if(asserted&1)return 1;
    if(asserted&2)return 0;
    if(mask==1)return 1;
    if(mask==2)return 0;
    if(mask==3)return closed;
    if((previous&1)&&!(mask&1))return 0;
    /* Travel between endpoints is not a confirmed close. */
    return closed;
}
static void open_lid(void) {
#ifdef MINIMAL_TUI_TEST
    const char *test=getenv("MINIMAL_TEST_LID_FD");
    if(test){int fd=atoi(test);if(fd>2){lid_fd=fcntl(fd,F_DUPFD_CLOEXEC,3);if(lid_fd>=0)fcntl(lid_fd,F_SETFL,O_NONBLOCK);}lid_caps=3;lid_previous=lid_mask=lid_closed=0;return;}
#endif
    const char *tty=ttyname(0);if(!tty||strcmp(tty,"/dev/tty1"))return;
    glob_t g={0};if(!glob("/dev/input/event*",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++){
        int fd=open(g.gl_pathv[i],O_RDONLY|O_NONBLOCK|O_CLOEXEC);if(fd<0)continue;
        char name[128]={0};unsigned char bits[(SW_MAX/8)+1]={0};
        if(ioctl(fd,EVIOCGNAME(sizeof name),name)>=0&&!strcmp(name,"gpio-keys")&&ioctl(fd,EVIOCGBIT(EV_SW,sizeof bits),bits)>=0&&
          ((bits[SW_LID/8]&(1u<<(SW_LID%8)))||(bits[SW_KEYPAD_SLIDE/8]&(1u<<(SW_KEYPAD_SLIDE%8))))){
            int m=switch_mask(fd);if(m>=0){lid_fd=fd;lid_caps=((bits[SW_LID/8]>>(SW_LID%8))&1)|(((bits[SW_KEYPAD_SLIDE/8]>>(SW_KEYPAD_SLIDE%8))&1)<<1);
                lid_previous=lid_mask=m;lid_closed=cover_closed(m,0,lid_caps,0);break;}
        }close(fd);
    }globfree(&g);
}
static void close_power(void) {
    if(power_fd>=0)close(power_fd);
    power_fd=-1; power_down=-1; power_sync=1;
}
static void open_power(void) {
#ifdef MINIMAL_TUI_TEST
    /* Test-only inherited pipe carrying native input_event records. */
    const char *test=getenv("MINIMAL_TEST_POWER_FD");
    if(test){int fd=atoi(test);if(fd>2){power_fd=fcntl(fd,F_DUPFD_CLOEXEC,3);if(power_fd>=0)fcntl(power_fd,F_SETFL,O_NONBLOCK);}return;}
#endif
    const char *tty=ttyname(0);
    if(!tty||strcmp(tty,"/dev/tty1"))return;
    glob_t g={0};
    if(!glob("/dev/input/event*",0,NULL,&g))for(size_t i=0;i<g.gl_pathc;i++){
        int fd=open(g.gl_pathv[i],O_RDONLY|O_NONBLOCK|O_CLOEXEC);
        if(fd<0)continue;
        char name[128]={0}; unsigned char bits[(KEY_MAX/8)+1]={0}; int clockid=CLOCK_MONOTONIC;
        if(ioctl(fd,EVIOCGNAME(sizeof name),name)>=0&&!strcmp(name,"pm8941_pwrkey")&&
           ioctl(fd,EVIOCGBIT(EV_KEY,sizeof bits),bits)>=0&&(bits[KEY_POWER/8]&(1u<<(KEY_POWER%8)))&&
           ioctl(fd,EVIOCSCLOCKID,&clockid)==0){power_fd=fd;break;}
        close(fd);
    }
    globfree(&g);
}
static void cleanup(void) { compact_off();display_on();restore_dim();close_lid();close_power(); cooked(); font_off(); }
static void size(void) { struct winsize w; if(ioctl(1,TIOCGWINSZ,&w)==0 && w.ws_col>=20 && w.ws_row>=10) { cols=w.ws_col; rows=w.ws_row; } }
static void pos(int r,int c) { printf("\033[%d;%dH",r,c); }
static void safe(const char *s,int max) { for(int i=0;s[i] && i<max;i++){ unsigned char c=(unsigned char)s[i]; putchar(c>=32&&c<=126?c:'?'); } }
static void line(int r,const char *s) { pos(r,1); printf("\033[K"); safe(s,cols-1); }
static void statusline(char *temp,size_t n) {
    char battery[12]="?", input[12]="?", date[12]="", note[12]="";
    glob_t g={0}; if(!glob("/sys/class/power_supply/*/capacity",0,NULL,&g) && g.gl_pathc) readword(g.gl_pathv[0],battery,sizeof battery); globfree(&g);
    readword(statepath,input,sizeof input); readword(notifyfile,note,sizeof note);
    time_t now=time(NULL); struct tm *tm=localtime(&now); if(tm) strftime(date,sizeof date,"%H:%M",tm);
    snprintf(temp,n,"%.3s %.3s%% %s W%s%s",input,battery,date,wifi_signal,
      !strcmp(note,"CALL")?" C":!strcmp(note,"SMS")?" S":"");
}
static void bar(const char *title,const char *left,const char *right) {
    size(); printf("\033[0;32;40m\033[2J\033[H\033[?25l");
    statusline(shown,sizeof shown); line(1,shown);
    pos(2,1); for(int i=0;i<cols-1;i++) putchar('-');
    line(3,title); pos(4,1); for(int i=0;i<cols-1;i++) putchar('-');
    pos(rows-1,1); for(int i=0;i<cols-1;i++) putchar('-');
    pos(rows,1); printf("\033[7m"); safe(left,cols/2); pos(rows,cols-(int)strlen(right)); safe(right,cols/2); printf("\033[0;32;40m");
}
/* Short, complete physical press only. Ignore repeats, incomplete presses,
 * dropped evdev frames and stale events queued while the UI was busy. */
static int power_event(void) {
    struct input_event ev;
    for(;;){
        ssize_t n=read(power_fd,&ev,sizeof ev);
        if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return 0;
        if(n!=(ssize_t)sizeof ev){close_power();return 0;}
        if(ev.type==EV_SYN){
            if(ev.code==SYN_DROPPED){power_sync=0;power_down=-1;}
            else if(ev.code==SYN_REPORT)power_sync=1;
        }
        if(!power_sync||ev.type!=EV_KEY||ev.code!=KEY_POWER)continue;
        struct timespec ts; if(clock_gettime(CLOCK_MONOTONIC,&ts)<0)continue;
        long long now=(long long)ts.tv_sec*1000+ts.tv_nsec/1000000;
        long long at=(long long)ev.input_event_sec*1000+ev.input_event_usec/1000;
        if(at>now||now-at>2000){power_down=-1;continue;}
        if(ev.value==1){if(power_down<0)power_down=at;}
        else if(ev.value==0){
            long long down=power_down;power_down=-1;
            if(down>=0&&at>=down&&at-down<1000)return 1;
        }
    }
}
static int lid_event(void) {
    struct input_event ev;
    for(;;){
        ssize_t n=read(lid_fd,&ev,sizeof ev);
        if(n<0&&errno==EINTR)continue;
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK))return 0;
        if(n!=(ssize_t)sizeof ev){close_lid();return 0;}
        if(ev.type==EV_SYN&&ev.code==SYN_DROPPED){lid_sync=0;continue;}
        if(ev.type==EV_SYN&&ev.code==SYN_REPORT){
            if(!lid_sync){int m=switch_mask(lid_fd);if(m<0){close_lid();return 0;}lid_mask=m;lid_sync=1;}
            int closed=cover_closed(lid_mask,lid_previous,lid_caps,lid_closed);lid_previous=lid_mask;if(closed!=lid_closed){lid_closed=closed;return closed?LID_CLOSE:LID_OPEN;}
        }else if(lid_sync&&ev.type==EV_SW&&(ev.code==SW_LID||ev.code==SW_KEYPAD_SLIDE)){
            int bit=ev.code==SW_LID?1:2;if(ev.value==1)lid_mask|=bit;else if(ev.value==0)lid_mask&=~bit;
        }
    }
}
static int readbyte(int ms) {
    struct pollfd p[3]={{.fd=0,.events=POLLIN},{.fd=power_fd,.events=POLLIN},{.fd=lid_fd,.events=POLLIN}};
    int n=poll(p,3,ms); if(stopping)return END;
    if(n<0)return errno==EINTR?TICK:END;
    if(!n)return TICK;
    if(p[2].revents&(POLLERR|POLLHUP|POLLNVAL))close_lid();
    else if(p[2].revents&POLLIN){int c=lid_event();if(c)return c;}
    if(p[1].revents&(POLLERR|POLLHUP|POLLNVAL))close_power();
    else if((p[1].revents&POLLIN)&&power_event())return POWER;
    if(p[0].revents&(POLLIN|POLLHUP|POLLERR|POLLNVAL)){unsigned char c;return read(0,&c,1)==1?c:END;}
    return TICK;
}
static void centered(int r,const char *s) {
    int len=(int)strlen(s);if(len>cols-1)len=cols-1;
    pos(r,1);printf("\033[K");pos(r,(cols-len)/2+1);safe(s,len);
}
/* Separate TUI credential, never the Unix root or SSH password. */
static int valid_hash(const char *h) {
    const char *prefix="$6$rounds=100000$";size_t n=strlen(prefix);
    return strlen(h)==n+16+1+86&&!strncmp(h,prefix,n)&&h[n+16]=='$'&&
        strspn(h+n,"0123456789abcdef")==16&&strspn(h+n+17,"./0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz")==86;
}
/* Legacy files contain only the hash. The optional second line stores the
 * credential type and trigger settings atomically with the same hash. */
static int valid_options(struct lock_options o) {
    return (o.pin==0||o.pin==1)&&(o.cover==0||o.cover==1)&&(o.power==0||o.power==1)&&
        (o.timeout==0||o.timeout==5||o.timeout==10||o.timeout==30||o.timeout==60);
}
static int load_hash(char h[HASHMAX]) {
    int fd=open(password_path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW);if(fd<0)return errno==ENOENT?0:-1;
    char record[256];struct stat st;int ok=fstat(fd,&st)==0&&S_ISREG(st.st_mode)&&st.st_uid==geteuid()&&!(st.st_mode&077);
    ssize_t n=ok?read(fd,record,sizeof record-1):-1;close(fd);
    if(n<=0||n>=(ssize_t)sizeof record-1||record[n-1]!='\n'||memchr(record,0,(size_t)n))return -1;
    record[n]=0;char *rest=strchr(record,'\n');*rest++=0;
    struct lock_options o={0,1,1,10};int used=0;
    if(*rest&&(sscanf(rest,"v1 %d %d %d %d%n",&o.pin,&o.cover,&o.power,&o.timeout,&used)!=4||
        strcmp(rest+used,"\n")||!valid_options(o)))return -1;
    if(!strcmp(record,"-")&&*rest){o.pin=1;lock_options=o;h[0]=0;return 0;}
    if(!valid_hash(record))return -1;
    memcpy(h,record,strlen(record)+1);lock_options=o;wipe(record,sizeof record);return 1;
}
static int valid_secret(const char *secret,int pin) {
    size_t n=strlen(secret);
    return pin?n>=4&&n<=8&&strspn(secret,"0123456789")==n:n>=8&&n<PASSMAX;
}
static int password_hash(const char *password,const char *salt,char h[HASHMAX]) {
    char out[256];const char *args[]={"/bin/busybox","mkpasswd","-m","sha512","-S",salt,"-P","0",NULL};
    int rc=capture(args,password,out,sizeof out);out[strcspn(out,"\r\n")]=0;
    int ok=rc==0&&valid_hash(out);if(ok)memcpy(h,out,strlen(out)+1);wipe(out,sizeof out);return ok;
}
static int verify_password(const char *password,const char *h) {
    char salt[40],candidate[HASHMAX];size_t n=strlen("$6$rounds=100000$")+16;
    memcpy(salt,h+3,n-3);salt[n-3]=0;
    if(!password_hash(password,salt,candidate))return 0;
    unsigned diff=0;for(size_t i=0;i<strlen(h);i++)diff|=(unsigned char)(h[i]^candidate[i]);wipe(candidate,sizeof candidate);return !diff;
}
static int save_lock_record(const char *hash,struct lock_options o) {
    char tmp[256],record[256];if(!valid_options(o)||(*hash&&!valid_hash(hash)))return 0;
    int n=snprintf(tmp,sizeof tmp,"%s.XXXXXX",password_path);if(n<0||(size_t)n>=sizeof tmp)return 0;
    int len=snprintf(record,sizeof record,"%s\nv1 %d %d %d %d\n",*hash?hash:"-",o.pin,o.cover,o.power,o.timeout);
    if(len<0||(size_t)len>=sizeof record)return 0;
    int fd=mkstemp(tmp);if(fd<0)return 0;
    int ok=fchmod(fd,0600)==0&&write(fd,record,(size_t)len)==len&&fsync(fd)==0;
    if(close(fd)<0)ok=0;
    if(ok)ok=rename(tmp,password_path)==0;
    if(!ok)unlink(tmp);else lock_options=o;
    wipe(record,sizeof record);return ok;
}
static int save_password(const char *password,struct lock_options o) {
    unsigned char random[8];char salt[40]="rounds=100000$",h[HASHMAX];
    if(!o.pin||!valid_secret(password,1)||getrandom(random,sizeof random,0)!=(ssize_t)sizeof random)return 0;
    size_t pos=strlen(salt);for(size_t i=0;i<sizeof random;i++)snprintf(salt+pos+2*i,3,"%02x",random[i]);
    if(!password_hash(password,salt,h))return 0;
    int ok=save_lock_record(h,o);wipe(h,sizeof h);return ok;
}
static int password_active(void) {char h[HASHMAX];int n=load_hash(h);wipe(h,sizeof h);return n;}
static int local_console(void) {
#ifdef MINIMAL_TUI_TEST
    if(getenv("MINIMAL_TEST_PASSWORD_FILE"))return 1;
#endif
    const char *tty=ttyname(0);return tty&&!strcmp(tty,"/dev/tty1");
}
static int lock_trigger(int c) {return c==POWER?lock_options.power:(c==LID_CLOSE||c==LID_OPEN)&&lock_options.cover;}
static int lock_wake_event(int c) {return c==POWER||c==LID_CLOSE||c==LID_OPEN;}
static long long lock_deadline(void) {return monotonic_ms()+(long long)lock_options.timeout*1000;}
static void pin_mode(void) {char input[12]="";readword(statepath,input,sizeof input);if(strcmp(input,"123"))mode(1);}
static void lock_screen(int trigger) {
    int resume_compact=compact_active;compact_off();
    char input[12]="123",password[PASSMAX]={0},first[PASSMAX]={0},hash[HASHMAX]={0},mask[PASSMAX];
    readword(statepath,input,sizeof input);int numeric=!strcmp(input,"123");
    int configured=load_hash(hash),phase=0,migrating=0,redraw=1,blank_failed=0,esc=0;size_t len=0;
    const char *message="";long long deadline=lock_deadline();
    /* No credential: blank only, then resume the same UI on wake.
     * A missing PIN is not an invitation to create one outside Settings.
     * Invalid credential records still take the authenticated/error path. */
    if(configured==0){
        tcflush(0,TCIFLUSH);
        if((trigger==POWER||trigger==LID_CLOSE||trigger==IDLE_SLEEP)&&display_off()){
            while(!stopping&&!ended&&dark){
                int c=readbyte(-1);
                if(c==END){ended=1;break;}
                if(c==POWER||(c==LID_OPEN&&lock_options.cover)||
                   (!lock_wake_event(c)&&c!=TICK&&(trigger==IDLE_SLEEP||(power_fd<0&&(!lock_options.cover||lid_fd<0)))))
                    display_on();
            }
        }
        tcflush(0,TCIFLUSH);
        if(resume_compact&&!ended&&!stopping)compact_on();
        activity();return;
    }
    mode(1);tcflush(0,TCIFLUSH);
    if(trigger==POWER||trigger==LID_CLOSE||trigger==IDLE_SLEEP)blank_failed=!display_off();
    while(!stopping&&!ended){
        int pin=lock_options.pin||migrating;
        if(!dark&&redraw){
            char clock[12]="--:--",date[32]="";time_t now=time(NULL);struct tm *tm=localtime(&now);
            if(tm){strftime(clock,sizeof clock,"%H:%M",tm);strftime(date,sizeof date,"%a, %d %b",tm);}
            bar(sim_header,"Unlock","Clear");centered(5,clock);centered(6,date);centered(7,"[ LOCKED ]");
            centered(8,configured<0?"Credential file error":pin?(!migrating?"Enter PIN":phase?"Confirm PIN":"Set PIN (4-8)"):"Enter old password");
            memset(mask,'*',len);mask[len]=0;centered(9,mask);
            if(rows>=14){centered(10,monotonic_ms()<retry_at?"Wait 5 seconds":message);centered(rows-2,blank_failed?"Backlight unavailable":pin?"Digits / Clear: Esc":"# Mode / Clear: Esc");}
            fflush(stdout);redraw=0;
        }
        long long now=monotonic_ms();if(retry_at&&now>=retry_at){retry_at=0;redraw=1;}int wait=dark?-1:1000;
        if(lock_options.timeout&&!dark&&!blank_failed&&now>=deadline){wipe(password,sizeof password);wipe(first,sizeof first);len=0;phase=0;migrating=0;esc=0;blank_failed=!display_off();redraw=1;continue;}
        int c=readbyte(wait);
        if(c==END){ended=1;break;}
        if(lock_wake_event(c)){
            /* Disabled triggers cannot put an unlocked TUI to sleep, but
             * power can always wake a locked display. */
            if(c!=POWER&&!lock_options.cover)continue;
            wipe(password,sizeof password);wipe(first,sizeof first);len=0;phase=0;migrating=0;esc=0;message="";tcflush(0,TCIFLUSH);mode(1);
            if(c==LID_CLOSE||(c==POWER&&!dark&&!blank_failed)){blank_failed=!display_off();}
            else {blank_failed=!display_on();deadline=lock_deadline();}
            redraw=1;continue;
        }
        if(dark){if(c!=TICK&&(trigger==IDLE_SLEEP||(power_fd<0&&(!lock_options.cover||lid_fd<0)))){display_on();tcflush(0,TCIFLUSH);deadline=lock_deadline();redraw=1;}continue;}
        if(c==TICK){if(pin)pin_mode();if(esc)esc=0;char nowline[128];statusline(nowline,sizeof nowline);if(strcmp(nowline,shown))redraw=1;continue;}
        deadline=lock_deadline();redraw=1;
        if(esc==1&&(c=='['||c=='O')){esc=2;continue;}
        if(esc==2){esc=0;continue;}
        esc=0;
        if(c==27){wipe(password,sizeof password);len=0;esc=1;continue;}
        if(c==127||c==8){if(len)password[--len]=0;continue;}
        if(c=='\r'||c=='\n'||c=='\t'){
            if(configured<0||monotonic_ms()<retry_at){wipe(password,sizeof password);len=0;continue;}
            if(!migrating){
                if(valid_secret(password,pin)&&verify_password(password,hash)){
                    retry_at=0;if(pin)break;
                    /* Authenticate the old password before requiring a new PIN. */
                    migrating=1;phase=0;message="Set a new PIN";mode(1);
                }else {retry_at=monotonic_ms()+5000;message=pin?"Incorrect PIN":"Incorrect password";}
            }else if(!valid_secret(password,1)){message="Use 4-8 digits";}
            else if(!phase){memcpy(first,password,len+1);phase=1;message="";}
            else if(strcmp(first,password)){phase=0;wipe(first,sizeof first);message="PINs differ";}
            else {struct lock_options o=lock_options;o.pin=1;if(save_password(password,o))break;
                phase=0;wipe(first,sizeof first);message="Unable to save";}
            wipe(password,sizeof password);len=0;continue;
        }
        if(pin){if(c>='0'&&c<='9'&&len<9){password[len++]=(char)c;password[len]=0;}else if(c>=32&&c<=126)pin_mode();}
        else if(c>=32&&c<=126&&len<PASSMAX-1){password[len++]=(char)c;password[len]=0;}
    }
    wipe(password,sizeof password);wipe(first,sizeof first);wipe(hash,sizeof hash);
    display_on();mode(numeric);tcflush(0,TCIFLUSH);
    if(resume_compact&&!ended&&!stopping)compact_on();
    activity();
}
static int keybyte(int ms) {
    int c=readbyte(ms);if(lock_trigger(c)){activity();lock_screen(c);activity();return ended||stopping?END:POWER;}return c;
}
static long long idle_ms(int seconds) {
#if defined(MINIMAL_TUI_TEST) && defined(MINIMAL_TEST_IDLE_UNIT_MS)
    return (long long)seconds*MINIMAL_TEST_IDLE_UNIT_MS;
#else
    return (long long)seconds*1000;
#endif
}
static int idle_update(void) {
    if(!local_console())return 0;
    if(!last_activity)activity();
    long long elapsed=monotonic_ms()-last_activity;
    if(display_options.timeout&&elapsed>=idle_ms(display_options.timeout)){
        activity();lock_screen(IDLE_SLEEP);activity();return 1;
    }
    if(display_options.dim&&!dim_attempted&&elapsed>=idle_ms(display_options.dim)){
        dim_attempted=1;int n=read_brightness();
        if(n>1&&write_number(brightness_path,n/2))dim_saved=n;
    }
    return 0;
}
static int key(void) {
    int c; for(;;){
        if(idle_update()){c=ended||stopping?END:TICK;break;}
        c=readbyte(300);
        if(lock_trigger(c)){activity();lock_screen(c);activity();c=ended||stopping?END:TICK;break;}
        if(c!=TICK){activity();break;}
        char now[128];statusline(now,sizeof now);if(strcmp(now,shown))return TICK;
    }
    if(c==27) { int a=keybyte(35); if(a==POWER)return TICK; if(a==END){ended=1;return END;} if(a!='[' && a!='O') return BACK; int b=keybyte(35); switch(b){case 'A':return UP;case 'B':return DOWN;case 'C':return RIGHT;case 'D':return LEFT;case END:ended=1;return END;default:return TICK;} }
    if(c==3) {gohome=1;return HOME;} if(c==END){ended=1;return END;} if(c=='\r'||c=='\n'||c=='\t') return OK; return c;
}
static int cancel(int c) { return c==BACK||c==HOME||c==END; }
/* Alpine's reserved nobody identity. Read the local account directly rather
 * than using dynamic NSS from the statically linked ARM TUI. Fail closed. */
static int browser_identity(void) {
    FILE *f=fopen("/etc/passwd","r");if(!f)return 0;
    char line[512];unsigned uid,gid;int ok=0;
    while(fgets(line,sizeof line,f))if(!strncmp(line,"nobody:",7)){
        ok=sscanf(line,"nobody:%*[^:]:%u:%u:",&uid,&gid)==2&&uid==65534&&gid==65534;break;
    }
    fclose(f);return ok;
}
/* Capture bounded output while draining the pipe; no untrusted terminal escape sequences. */
static int capture_as(const char *const args[],const char *input,char *out,size_t len,int browser) {
    out[0]=0; int p[2]; if(pipe(p)<0){snprintf(out,len,"Cannot start operation.");return -1;}
    int in[2]; if(pipe(in)<0){close(p[0]);close(p[1]);return -1;}
    /* All input fields are <=1023 bytes, below Linux PIPE_BUF. */
    if(input && (strlen(input)>1023 || write(in[1],input,strlen(input))!=(ssize_t)strlen(input) || write(in[1],"\n",1)!=1)){close(in[0]);close(in[1]);close(p[0]);close(p[1]);return -1;}
    close(in[1]);
    pid_t child=fork(); if(child==0){dup2(in[0],0);dup2(p[1],1);dup2(p[1],2);close(p[0]);close(p[1]);close(in[0]);
        if(browser){
#ifdef MINIMAL_TUI_TEST
            const char *helper=getenv("MINIMAL_TEST_BROWSER_HELPER");if(helper){execl(helper,helper,args[4],(char*)0);_exit(127);}
#endif
            if(!browser_identity()||setgroups(0,NULL)||setgid(65534)||setuid(65534)||getuid()!=65534||geteuid()!=65534||getgid()!=65534||getegid()!=65534||prctl(PR_SET_NO_NEW_PRIVS,1,0,0,0)||chdir("/"))_exit(126);
            char *const env[]={"PATH=/usr/bin:/bin","HOME=/var/empty","LC_ALL=C",NULL};
            execve(args[0],(char *const*)args,env);
        }else execvp(args[0],(char *const*)args);
        _exit(127);}
    close(in[0]);close(p[1]); size_t used=0; out[0]=0; if(child<0){close(p[0]);return -1;}
    char chunk[512]; ssize_t n; while((n=read(p[0],chunk,sizeof chunk))!=0){if(n<0){if(errno==EINTR)continue;break;} for(ssize_t i=0;i<n;i++) if(used+1<len) out[used++]=chunk[i]?chunk[i]:'?';} close(p[0]);out[used]=0;
    int status=0; pid_t w; do{w=waitpid(child,&status,0);}while(w<0&&errno==EINTR);return w>0&&WIFEXITED(status)?WEXITSTATUS(status):-1;
}
static int capture(const char *const args[],const char *input,char *out,size_t len) {return capture_as(args,input,out,len,0);}
/* Exact machine-readable fields; never use a modem-wide value for both SIMs. */
static int field(const char *out,const char *key,char *value,size_t cap) {
  size_t len=strlen(key);
  for(const char *p=out;*p;){
    const char *end=strchr(p,'\n'); if(!end)end=p+strlen(p);
    if((size_t)(end-p)>len&&!strncmp(p,key,len)){
      const char *v=p+len; while(v<end&&(*v==' '||*v=='\t'))v++;
      if(v<end&&*v==':'){
        v++; while(v<end&&(*v==' '||*v=='\t'))v++;
        const char *e=end; while(e>v&&(e[-1]==' '||e[-1]=='\r'||e[-1]=='\t'))e--;
        if((size_t)(e-v)>=cap)return 0;
        memcpy(value,v,(size_t)(e-v)); value[e-v]=0; return 1;
      }
    }
    p=*end?end+1:end;
  }
  return 0;
}
static int percentage(const char *s) {
  if(!*s||strlen(s)>3)return -1;
  int x=0; for(;*s;s++){if(*s<'0'||*s>'9')return -1;x=x*10+*s-'0';}
  return x<=100?x:-1;
}
static const char *radio_generation(const char *out) {
  int gen=0; char key[80],v[32];
  for(int i=1;i<=16;i++){
    snprintf(key,sizeof key,"modem.generic.access-technologies.value[%d]",i);
    if(!field(out,key,v,sizeof v))break;
    int g=0;
    if(!strcmp(v,"gsm")||!strcmp(v,"gsm-compact")||!strcmp(v,"gprs")||!strcmp(v,"edge"))g=2;
    else if(!strcmp(v,"umts")||!strcmp(v,"hsdpa")||!strcmp(v,"hsupa")||!strcmp(v,"hspa")||!strcmp(v,"hspa+"))g=3;
    else if(!strcmp(v,"lte"))g=4;
    else if(!strcmp(v,"5gnr"))g=5;
    if(!g||(gen&&gen!=g))return "?G";
    gen=g;
  }
  return gen==2?"2G":gen==3?"3G":gen==4?"4G":gen==5?"5G":"?G";
}
static int wifi_radio(void) {
  char out[128];const char *radio[]={"env","LC_ALL=C","nmcli","--wait","3","radio","wifi",NULL};
  if(capture(radio,NULL,out,sizeof out))return -1;
  return !strcmp(out,"enabled\n")?1:!strcmp(out,"disabled\n")?0:-1;
}
static void refresh_wifi(void) {
  char out[2048]; strcpy(wifi_signal,"--");
  int radio=wifi_radio();if(!radio){strcpy(wifi_signal,"OFF");return;}if(radio<0)return;
  const char *args[]={"env","LC_ALL=C","nmcli","--wait","3","-t","-f","IN-USE,SIGNAL","device","wifi","list","--rescan","no","ifname","wlan0",NULL};
  if(capture(args,NULL,out,sizeof out)!=0)return;
  int active=0,pct=-1;
  for(char *p=out;*p;){
    char *end=strchr(p,'\n'); if(end)*end=0;
    if(!strncmp(p,"*:",2)){active++;pct=percentage(p+2);}
    if(!end)break;
    p=end+1;
  }
  if(active==1&&pct>=0)snprintf(wifi_signal,sizeof wifi_signal,"%d%%",pct);
}
static int modem_snapshot(char *out,size_t cap) {
  /* Match the existing phone wrapper's single-modem restriction. */
  char id[16];
  const char *list[]={"env","LC_ALL=C","mmcli","-L","--timeout=3",NULL};
  if(capture(list,NULL,out,cap)!=0)return 0;
  const char *prefix="/org/freedesktop/ModemManager1/Modem/";
  const char *p=strstr(out,prefix); if(!p)return 0;
  p+=strlen(prefix); size_t len=strspn(p,"0123456789");
  if(!len||len>=sizeof id||(p[len]&&!isspace((unsigned char)p[len]))||strstr(p+len,prefix))return 0;
  memcpy(id,p,len);id[len]=0;
  const char *args[]={"env","LC_ALL=C","mmcli","-m",id,"-K","--timeout=3",NULL};
  if(capture(args,NULL,out,cap)!=0)return 0;
  return 1;
}
static int active_slot;
static void refresh_modem(void) {
  char b[64],out[OUTMAX],v[64]; const char *a[]={"minimal-modem","status",NULL};
  active_slot=0;
  if(capture(a,NULL,b,sizeof b)==0){b[strcspn(b,"\r\n")]=0; if(!strcmp(b,"ON")||!strcmp(b,"OFF")||!strcmp(b,"PARTIAL"))snprintf(modem,sizeof modem,"%.15s",b);else strcpy(modem,"UNKNOWN");}else strcpy(modem,"UNKNOWN");
  for(int i=0;i<2;i++)strcpy(sim_status[i],!strcmp(modem,"OFF")?"OFF":"--V?");
  if(strcmp(modem,"ON")||!modem_snapshot(out,sizeof out))return;
  if(!field(out,"modem.generic.primary-sim-slot",v,sizeof v))return;
  int slot=!strcmp(v,"1")?0:!strcmp(v,"2")?1:-1; if(slot<0)return;
  active_slot=slot+1;
  if(field(out,"modem.generic.state",v,sizeof v)&&!strcmp(v,"disabled")){
    strcpy(sim_status[0],"OFF");strcpy(sim_status[1],"OFF");return;
  }
  if(!field(out,"modem.3gpp.registration-state",v,sizeof v))return;
  if(!strcmp(v,"idle")||!strcmp(v,"searching")||!strcmp(v,"denied")){strcpy(sim_status[slot],"NSV?");return;}
  if(strcmp(v,"home")&&strcmp(v,"roaming"))return;
  int pct=-1;
  if(field(out,"modem.generic.signal-quality.recent",v,sizeof v)&&!strcmp(v,"yes")&&
     field(out,"modem.generic.signal-quality.value",v,sizeof v))pct=percentage(v);
  const char *rat=radio_generation(out);
  /* This profile has no verified IMS/VoLTE registration source. */
  if(pct>=0)snprintf(sim_status[slot],sizeof sim_status[slot],"%s%d%%V?",rat,pct);
  else snprintf(sim_status[slot],sizeof sim_status[slot],"%s--V?",rat);
}
/* All lists use the main menu's nine-slot grid. Short menus leave the
 * remaining slots empty, rather than stretching rows or changing typography.
 * Long menus scroll within the same grid. A one-character marks string
 * supplies the same icon to every item (e.g. dynamic WLAN scan results). */
#define MENU_SLOTS 9
#define MENU_FIRST_ROW 6
static int menu(const char *title,const char *const *items,int n,const char *marks,int mainmenu) {
    if(n<=0)return -1;
    size_t mark_count=marks?strlen(marks):0;
    int sel=0, top=0; mode(1);
    for(;;){
        if(stopping||ended||gohome)return -1;
        bar(title,"Select",mainmenu?"Home":"Back");
        int room=rows-7, slots=room<MENU_SLOTS?room:MENU_SLOTS;
        if(top>n-slots)top=n>slots?n-slots:0;
        if(sel<top)top=sel;
        if(sel>=top+slots)top=sel-slots+1;
        for(int i=top;i<n&&i<top+slots;i++){
            int r=MENU_FIRST_ROW+(slots>1?(i-top)*(room-1)/(slots-1):0);
            pos(r,1);
            if(i==sel)printf("\033[7m\033[K");
            icon(mark_count==1?marks[0]:mark_count==(size_t)n?marks[i]:'>');
            putchar(' ');
            safe(items[i],cols-3);
            if(i==sel)printf("\033[0;32;40m");
        }
        fflush(stdout);
        int c=key();
        if(cancel(c)||c=='0'||c==LEFT)return -1;
        if(c==UP)sel=(sel+n-1)%n;
        else if(c==DOWN)sel=(sel+1)%n;
        else if(c==OK||c==RIGHT)return sel;
        else if(c>='1'&&c<='9'&&c-'1'<n)return c-'1';
    }
}
static void viewer(const char *title,const char *out,int failed) {
    int top=0; mode(1); for(;;){if(stopping||ended||gohome)return;bar(title,"OK","Back");int width=cols-1, room=rows-7, total=0, column=0;const char *p=out;
        if(failed)line(5,"Operation failed");else line(5,"Up/Down: scroll");pos(6,1);
        while(*p){unsigned char c=(unsigned char)*p++;if(c=='\r')continue;if(c=='\n'){total++;column=0;if(total>=top&&total<top+room)pos(6+total-top,1);continue;}if(column==width){total++;column=0;if(total>=top&&total<top+room)pos(6+total-top,1);}if(total>=top&&total<top+room)putchar(c>=32&&c<=126?c:' ');column++;}
        fflush(stdout);int c=key();if(cancel(c)||c==OK||c=='0')return;if(c==UP&&top>0)top--;if(c==DOWN&&top+room<=total)top++;
    }
}
static void verbose_viewer(const char *title,const char *out,int failed) {compact_on();viewer(title,out,failed);compact_off();}
static void operation(const char *title,const char *const args[],const char *input) {char out[OUTMAX];bar(title,"","Working");line(6,"Please wait...");fflush(stdout);int rc=capture(args,input,out,sizeof out);activity();tcflush(0,TCIFLUSH);verbose_viewer(title,*out?out:rc?"Unable to complete.":"Done.",rc!=0);}
#define RUN(title,...) do{const char *a[]={__VA_ARGS__,NULL};operation(title,a,NULL);}while(0)
static int edit_buffer(const char *title,char *buf,size_t cap,int numeric,int secret,int pin,int prefill) {
    if(!prefill)buf[0]=0;
    size_t len=strlen(buf),at=len;mode(numeric);
    for(;;){if(stopping||ended||gohome)return 0;bar(title,"OK","Back");if(pin)pin_mode();line(5,pin?"Digits / Down: delete":"# Mode   Down: delete");line(6,pin?"Left/Right":"Left/Right  Up: symbols");size_t width=(size_t)(cols-2), room=(size_t)(rows-10);if(room<1)room=1;
        size_t first=at/width>=room?(at/width-room+1)*width:0;for(size_t i=first;i<=len&&i<first+room*width;i++){pos(8+(int)((i-first)/width),1+(int)((i-first)%width));if(i==at)printf("\033[7m");putchar(i==len?' ':secret?'*':buf[i]);if(i==at)printf("\033[0;32;40m");}fflush(stdout);
        int c=key();if(cancel(c))return 0;if(c==OK)return len>0||secret;
        if(c==UP&&!pin){const char *symbols[]={"+", "*", "#", "@", ".", ",", "?", "!", "-", "_", "/", "Space"};const char values[]="+*#@.,?!-_/ ";
            const char *extended[]={"+", "*", "#", "@", ".", ",", "?", "!", "-", "_", "/", "Space", ":", "=", "&", "%", "~", ";", "(", ")", "'", "\""};const char extended_values[]="+*#@.,?!-_/ :=&%~;()'\"";
            int k=prefill?menu("Symbols",extended,COUNT(extended),">",0):menu("Symbols",symbols,COUNT(symbols),">",0);mode(numeric);c=k>=0?(prefill?extended_values[k]:values[k]):TICK;}
        if(c==LEFT&&at>0)at--;else if(c==RIGHT&&at<len)at++;else if((c==127||c==8||c==DOWN)&&at>0){memmove(buf+at-1,buf+at,len-at+1);at--;len--;}else if(c>=32&&c<=126&&(!pin||(c>='0'&&c<='9'&&len<9))&&len+1<cap){memmove(buf+at+1,buf+at,len-at+1);buf[at++]=(char)c;len++;}}
}
static int edit_field(const char *title,char *buf,size_t cap,int numeric,int secret,int pin) {return edit_buffer(title,buf,cap,numeric,secret,pin,0);}
static int edit(const char *title,char *buf,size_t cap,int numeric,int secret) {return edit_field(title,buf,cap,numeric,secret,0);}
static int confirm(const char *title) {const char *a[]={"Cancel","Yes"};return menu(title,a,2,"x+",0)==1;}
static void change_lock_secret(const char *h,int configured) {
    char old[PASSMAX]={0},next[PASSMAX]={0},again[PASSMAX]={0};struct lock_options o=lock_options;
    if(monotonic_ms()<retry_at)viewer("Lock screen","Wait 5 seconds.",1);
    else if(configured&&(!edit_field(o.pin?"Current PIN":"Current password",old,sizeof old,1,1,o.pin)||!valid_secret(old,o.pin)||!verify_password(old,h))){retry_at=monotonic_ms()+5000;viewer("Lock screen","Not changed.",1);}
    else if(edit_field("New PIN (4-8)",next,sizeof next,1,1,1)){
        if(!valid_secret(next,1))viewer("Lock screen","Use 4-8 digits.",1);
        else if(edit_field("Confirm PIN",again,sizeof again,1,1,1)){
            o.pin=1;
            if(strcmp(next,again))viewer("Lock screen","PINs differ.",1);
            else if(save_password(next,o))viewer("Lock screen","PIN saved.",0);
            else viewer("Lock screen","Unable to save.",1);
        }
    }
    wipe(old,sizeof old);wipe(next,sizeof next);wipe(again,sizeof again);
}
static void lock_settings(void) {
    while(!gohome&&!ended&&!stopping){
        char h[HASHMAX]={0},cover[24],power[24],timeout[24];int n=load_hash(h);
        if(n<0){viewer("Lock screen","Credential file error.",1);return;}
        snprintf(cover,sizeof cover,"Cover lock [%s]",lock_options.cover?"ON":"OFF");
        snprintf(power,sizeof power,"Power lock [%s]",lock_options.power?"ON":"OFF");
        if(lock_options.timeout)snprintf(timeout,sizeof timeout,"Timeout [%ds]",lock_options.timeout);else strcpy(timeout,"Timeout [OFF]");
        const char *a[]={n?"Change PIN":"Set PIN",cover,power,timeout};
        int i=menu("Lock screen",a,COUNT(a),"****",0);struct lock_options o=lock_options;int changed=0;
        if(i==0)change_lock_secret(h,n);
        else if(i==1){o.cover=!o.cover;changed=1;}
        else if(i==2){o.power=!o.power;changed=1;}
        else if(i==3){const char *times[]={"5 seconds","10 seconds","30 seconds","60 seconds","Off"};const int values[]={5,10,30,60,0};int j=menu("Lock timeout",times,COUNT(times),"BBBBB",0);if(j>=0){o.timeout=values[j];changed=1;}}
        if(changed&&!save_lock_record(h,o))viewer("Lock screen","Unable to save.",1);
        wipe(h,sizeof h);if(i<0)return;
    }
}
/* The builder preserves the base VERSION_ID; there is no separate
 * MiniBanana release number. Read it as data, never source os-release. */
static void base_version(char *out,size_t cap) {
    FILE *f=fopen("/etc/os-release","r");char linebuf[256];
    if(!f)return;
    while(fgets(linebuf,sizeof linebuf,f)){
        if(strncmp(linebuf,"VERSION_ID=",11))continue;
        char *v=linebuf+11;size_t n=strcspn(v,"\r\n");
        if(!v[n]&&!feof(f))break;
        v[n]=0;
        if(n>=2&&(*v=='"'||*v=='\'')&&v[n-1]==*v){v++;n-=2;v[n]=0;}
        if(n&&n<cap&&strspn(v,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-")==n)
            memcpy(out,v,n+1);
        break;
    }
    fclose(f);
}
static void about(void) {
    char version[64]="Unknown",out[512];struct utsname u;
    base_version(version,sizeof version);
    int known=uname(&u)==0;
    snprintf(out,sizeof out,"MiniBanana OS\nExperimental Linux\nNokia 8110 4G\nnokia-argon\nBase version:\n%s\nKernel:\n%s\nArchitecture: %s\nBased on Bananarchy\nby Luxferre\nThanks to Alpine Linux,\npostmarketOS/Nura,\nLinux and LK2nd.",
        version,known?u.release:"Unknown",known?u.machine:"Unknown");
    viewer("About",out,0);
}
static void display_settings(void) {
    if(!local_console()){viewer("Display","Available on local console.",1);return;}
    while(!gohome&&!ended){
        char dim[32],timeout[32],brightness[32];
        if(display_options.dim)snprintf(dim,sizeof dim,"Auto dim [%ds]",display_options.dim);else strcpy(dim,"Auto dim [Off]");
        if(display_options.timeout)snprintf(timeout,sizeof timeout,"Timeout [%ds]",display_options.timeout);else strcpy(timeout,"Timeout [Off]");
        if(display_options.brightness)snprintf(brightness,sizeof brightness,"Brightness [%d%%]",display_options.brightness);else strcpy(brightness,"Brightness [Current]");
        const char *a[]={dim,timeout,brightness};int i=menu("Display",a,COUNT(a),"*",0);if(i<0)return;
        struct display_options o=display_options;int choice;
        if(i==0){const char *v[]={"Off","10 seconds","15 seconds","30 seconds","60 seconds"};choice=menu("Auto dim",v,COUNT(v),"*",0);if(choice<0)continue;o.dim=dim_choices[choice];}
        else if(i==1){const char *v[]={"Off","30 seconds","60 seconds","2 minutes","5 minutes"};choice=menu("Screen timeout",v,COUNT(v),"*",0);if(choice<0)continue;o.timeout=timeout_choices[choice];}
        else {const char *v[]={"Current / system","25%","50%","75%","100%"};choice=menu("Brightness",v,COUNT(v),"*",0);if(choice<0)continue;o.brightness=brightness_choices[choice];}
        int old=read_brightness();
        if(i==2&&(!local_console()||!apply_brightness(o.brightness))){viewer("Display","Backlight unavailable.",1);continue;}
        if(!save_display(o)){if(i==2&&old>0)write_number(brightness_path,old);viewer("Display","Unable to save settings.",1);}
    }
}
static void settings(void) {
    const char *a[]={"Lock screen","Keypad help","About","Display"};
    while(!gohome&&!ended){int i=menu("Settings",a,COUNT(a),"*",0);if(i<0)return;
        if(i==3){display_settings();continue;}
        if(i==2){about();continue;}
        if(i==1){viewer("Keypad help","D-pad: move / OK\nLeft softkey: select\nRight softkey: back\nCall key: home\n# switches abc/ABC/123/Abc\nDown deletes in editor\nUp: symbols in editor\n1 punctuation, * asterisk\n0 back in menus\nTerminal: exit returns",0);continue;}
        lock_settings();
    }
}
static int cellular(void) {refresh_modem();if(!strcmp(modem,"ON"))return 1;viewer("Modem","Turn on modem from main menu.",0);return 0;}
static int modem_ready(void) {refresh_modem();if(!strcmp(modem,"ON"))return 1;viewer("Modem","Enable modem first.",0);return 0;}
static void operator_scan(void) {
  if(!modem_ready())return;
  char out[OUTMAX], codes[64][7], labels[64][128];const char *items[64];int n=0;
  const char *args[]={"phone","network","scan-list",NULL};
  bar("Network scan","","Working");line(6,"Scanning operators...");fflush(stdout);
  int rc=capture(args,NULL,out,sizeof out);tcflush(0,TCIFLUSH);
  if(rc){verbose_viewer("Network scan",*out?out:"Scan failed.",1);return;}
  for(int i=1;i<=256&&n<64;i++){
    char key[80],v[512];snprintf(key,sizeof key,"modem.3gpp.scan-networks.value[%d]",i);
    if(!field(out,key,v,sizeof v))break;
    const char *prefix="operator-code: ",*name=", operator-name: ",*rat=", access-technologies: ",*avail=", availability: ";
    if(strncmp(v,prefix,strlen(prefix)))continue;
    const char *code=v+strlen(prefix);size_t len=strspn(code,"0123456789");
    if((len!=5&&len!=6)||strncmp(code+len,name,strlen(name)))continue;
    const char *nm=code+len+strlen(name),*end=strstr(nm,rat),*status=end?strstr(end,avail):NULL;
    if(!status)continue;
    status+=strlen(avail);if(strcmp(status,"available")&&strcmp(status,"current"))continue;
    char id[7];memcpy(id,code,len);id[len]=0;int dup=0;
    for(int j=0;j<n;j++)if(!strcmp(codes[j],id))dup=1;
    if(dup)continue;
    strcpy(codes[n],id);snprintf(labels[n],sizeof labels[n],"%s %.*s",id,(int)(end-nm),nm);items[n]=labels[n];n++;
  }
  if(!n){verbose_viewer("Network scan",*out?out:"No selectable operators.",0);return;}
  int i=menu("Choose operator",items,n,"#",0);
  if(i>=0&&confirm("Register operator?")&&modem_ready())RUN("Operator","phone","network","select",codes[i]);
}
static void network(void){
  const char *a[]={"Status","Scan operators","Select by MCCMNC","Auto registration","Enable radio","Disable radio","Radio mode"};char b[128];
  while(!gohome&&!ended){int i=menu("Network",a,COUNT(a),"B#>++x*",0);if(i<0||!modem_ready())return;
    switch(i){case 0:RUN("Network","phone","network","status");break;
    case 1:operator_scan();break;
    case 2:if(edit("MCCMNC",b,sizeof b,1,0)&&modem_ready())RUN("Operator","phone","network","select",b);break;
    case 3:RUN("Network","phone","network","auto");break;
    case 4:RUN("Network","phone","network","on");break;
    case 5:if(confirm("Disable all radio?")&&modem_ready())RUN("Network","phone","network","off");break;
    case 6:{const char *r[]={"2G only","2G or 4G","4G only"},*v[]={"2g","2g4g","4g"};int j=menu("Radio mode",r,3,"#",0);if(j>=0&&modem_ready())RUN("Radio mode","phone","network","mode",v[j]);break;}
    }
  }
}
static void sim_choose(void){
  const char *a[]={"SIM 1","SIM 2"};int i=menu("Active SIM",a,2,"#",0);
  if(i>=0&&confirm("Switch active SIM?")&&modem_ready())RUN("Active SIM","phone","sim","select",i?"2":"1");
}
static void sim_settings(int slot){
  char title[24];snprintf(title,sizeof title,"SIM %d settings",slot);
  while(!gohome&&!ended){
    if(!modem_ready())return;
    const char *a[]={active_slot==slot?"SIM [active]":"Make active SIM","Network settings","VoLTE [unknown]","SIM toggle [N/A]"};
    int i=menu(title,a,4,"#W##",0);if(i<0)return;
    if(i==0){if(active_slot!=slot&&confirm("Switch active SIM?")&&modem_ready())RUN("Active SIM","phone","sim","select",slot==1?"1":"2");}
    else if(i==1){if(active_slot==slot)network();else viewer(title,"Select this SIM first.\nNetwork mode is modem-wide.",0);}
    else if(i==2)viewer(title,"VoLTE control unavailable.\nIMS status not verified.",0);
    else viewer(title,"Independent SIM enable/disable is not supported by the current interface. Use Active SIM to switch.",0);
  }
}
static void modemui(void){
  while(!gohome&&!ended){
    refresh_modem();
    if(!strcmp(modem,"OFF")){
      const char *a[]={"Enable modem"};if(menu("Modem",a,1,"+",0)<0)return;
      if(confirm("Enable modem?"))RUN("Modem","minimal-modem","on");
    }else if(!strcmp(modem,"ON")){
      char slot[24];if(active_slot)snprintf(slot,sizeof slot,"Active SIM [%d]",active_slot);else strcpy(slot,"Active SIM [?]");
      const char *a[]={"Disable modem",slot,"SIM 1 settings","SIM 2 settings","Network status"};
      int i=menu("Modem",a,5,"x###B",0);if(i<0)return;
      if(i==0){if(confirm("Disable modem?"))RUN("Modem","minimal-modem","off");}
      else if(i==1)sim_choose();else if(i==2||i==3)sim_settings(i-1);else if(modem_ready())RUN("Network","phone","network","status");
    }else{
      const char *a[]={"Disable modem"};if(menu("Modem state unknown",a,1,"x",0)<0)return;
      if(confirm("Stop modem stack?"))RUN("Modem","minimal-modem","off");
    }
  }
}
static void data(void){const char *a[]={"Connect","Disconnect","Status"};char b[128];while(!gohome&&!ended){switch(menu("Mobile data",a,3,"+xB",0)){case 0:if(edit("APN",b,sizeof b,0,0))RUN("Data","phone","data","on",b);break;case 1:RUN("Data","phone","data","off");break;case 2:RUN("Data","phone","data","status");break;default:return;}}}
static void clear_notice(const char *expected);
static void phoneui(void){clear_notice("CALL");const char *a[]={"Dial number","Active calls","Answer call","Hang up","Network","Mobile data"};char b[128];while(!gohome&&!ended){int i=menu("Phone",a,6,"PPPx##",0);if(i<0)return;if(!cellular())continue;switch(i){case 0:if(edit("Phone number",b,sizeof b,1,0)&&confirm("Place call?"))RUN("Call","phone","call",b);break;case 1:RUN("Calls","phone","calls");break;case 2:if(edit("Call ID",b,sizeof b,1,0))RUN("Answer","phone","answer",b);break;case 3:if(edit("Call ID",b,sizeof b,1,0))RUN("Hang up","phone","hangup",b);break;case 4:network();break;case 5:data();break;}}}
static void clear_notice(const char *expected){char note[12]="";readword(notifyfile,note,sizeof note);if(!strcmp(note,expected))unlink(notifyfile);}
static void messages(void){clear_notice("SMS");const char *a[]={"Inbox","Read message","New message"};char b[128],msg[1024];while(!gohome&&!ended){int i=menu("Messages",a,3,"@@+",0);if(i<0)return;if(!cellular())continue;switch(i){case 0:RUN("Inbox","phone","inbox");break;case 1:if(edit("Message ID",b,sizeof b,1,0))RUN("Message","phone","inbox",b);break;case 2:if(edit("Recipient",b,sizeof b,1,0)&&edit("Message",msg,sizeof msg,0,0)&&confirm("Send message?")){const char *v[]={"phone","sms",b,NULL};operation("Send message",v,msg);}break;}}}
static void contacts(void){const char *a[]={"List contacts","Add contact","Find contact"};char b[128],name[128];while(!gohome&&!ended){switch(menu("Contacts",a,3,"C+C",0)){case 0:RUN("Contacts","phone","contacts","list");break;case 1:if(edit("Name",name,sizeof name,0,0)&&edit("Number",b,sizeof b,1,0))RUN("Save contact","phone","contacts","add",name,b);break;case 2:if(edit("Find name",b,sizeof b,0,0))RUN("Contacts","phone","contacts","find",b);break;default:return;}}}
static void wifi_connect(const char *ssid){char pass[128];if(edit("Password (empty=open)",pass,sizeof pass,0,1)){const char *v[]={"phone","wifi","connect-stdin",ssid,NULL};operation("Connect WLAN",v,pass);memset(pass,0,sizeof pass);}}
static void wifi_scan(void){char out[OUTMAX], names[64][128];const char *items[64];int n=0;const char *v[]={"nmcli","-t","-e","yes","-f","SSID","device","wifi","list","--rescan","yes","ifname","wlan0",NULL};bar("WLAN scan","","Working");line(6,"Scanning networks...");fflush(stdout);int rc=capture(v,NULL,out,sizeof out);tcflush(0,TCIFLUSH);if(rc){verbose_viewer("WLAN scan",*out?out:"Scan failed.",1);return;}
    char *save=NULL;for(char *p=strtok_r(out,"\n",&save);p&&n<64;p=strtok_r(NULL,"\n",&save)){char b[128];size_t j=0;while(*p&&j<sizeof b-1){if(*p=='\\'&&p[1])p++;b[j++]=*p++;}b[j]=0;if(!j||*p)continue;int found=0;for(int i=0;i<n;i++)if(!strcmp(b,names[i]))found=1;if(!found){strcpy(names[n],b);items[n]=names[n];n++;}}
    if(!n){viewer("WLAN scan","No visible networks found.",0);return;}int i=menu("Choose network",items,n,"W",0);if(i>=0)wifi_connect(names[i]);}
static void wifi(void){
    const char *on[]={"Scan networks","Connect manually","Disconnect","Status","Disable WLAN"};
    const char *off[]={"Enable WLAN"},*unknown[]={"Retry status"};char b[128];
    while(!gohome&&!ended){
        int radio=wifi_radio();
        if(radio==0){strcpy(wifi_signal,"OFF");if(menu("WLAN",off,1,"+",0)<0)return;RUN("WLAN","phone","wifi","on");refresh_wifi();continue;}
        if(radio<0){strcpy(wifi_signal,"--");if(menu("WLAN unavailable",unknown,1,"B",0)<0)return;continue;}
        switch(menu("WLAN",on,COUNT(on),"WWxBx",0)){
        case 0:wifi_scan();break;case 1:if(edit("Network name",b,sizeof b,0,0))wifi_connect(b);break;
        case 2:RUN("WLAN","phone","wifi","disconnect");break;case 3:RUN("WLAN","phone","wifi","status");break;
        case 4:RUN("WLAN","phone","wifi","off");break;default:return;}
        refresh_wifi();
    }
}
static void sharing(const char *title,const char *type,int ap){
    const char *a[]={"Start sharing","Stop sharing","Sharing status"};char ssid[33],pass[64];
    while(!gohome&&!ended){switch(menu(title,a,3,"+xB",0)){
    case 0:if(ap){if(!strcmp(type,"mobile")&&!cellular())break;if(!edit("Hotspot name",ssid,sizeof ssid,0,0)||!edit("Password (8-63 chars)",pass,sizeof pass,0,1))break;if(!confirm("Start hotspot?")){memset(pass,0,sizeof pass);break;}const char *v[]={"minimal-sharing",type,ssid,NULL};operation(title,v,pass);memset(pass,0,sizeof pass);}else if(confirm("Enable USB sharing?"))RUN(title,"minimal-sharing","usb");break;
    case 1:if(confirm("Stop sharing?"))RUN(title,"minimal-sharing","off");break;
    case 2:RUN(title,"minimal-sharing","status");break;default:return;}}
}
static void connectivity(void){const char *a[]={"WLAN networks","Mobile hotspot","WLAN repeater","USB tethering","Connection status"};while(!gohome&&!ended){switch(menu("Connectivity",a,5,"W#WUB",0)){case 0:wifi();break;case 1:sharing("Mobile hotspot","mobile",1);break;case 2:sharing("WLAN repeater","repeater",1);break;case 3:sharing("USB tethering","usb",0);break;case 4:RUN("Sharing status","minimal-sharing","status");break;default:return;}}}
/* Read only the public key configured for the USB SSH server. */
static void ssh_fingerprint(void) {
  const char *args[]={"ssh-keygen","-l","-E","sha256","-f","/etc/ssh/ssh_host_ed25519_key.pub",NULL};
  char out[1024],fingerprint[64],display[128];
  unsigned bits=0;
  int rc=capture(args,NULL,out,sizeof out);
  size_t n=strlen(out);
  if(n&&out[n-1]=='\n')out[--n]=0;
  if(rc||n<10||strcmp(out+n-10," (ED25519)")||strchr(out,'\n')||
     sscanf(out,"%u %63s",&bits,fingerprint)!=2||bits!=256||
     strncmp(fingerprint,"SHA256:",7)||strlen(fingerprint)!=50||
     strspn(fingerprint+7,"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/")!=43){
    viewer("SSH fingerprint","Host key unavailable.\nCheck SSH service.",1);
    return;
  }
  /* Explicit short rows keep every character visible on the phone. */
  snprintf(display,sizeof display,"ED25519\nSHA256:\n%.16s\n%.16s\n%.11s",fingerprint+7,fingerprint+23,fingerprint+39);
  viewer("SSH fingerprint",display,0);
}
static void device_status(void) {
  const char *items[]={"Battery","Uptime","SSH fingerprint","Signal"};
  while(!gohome&&!ended&&!stopping){
    int on=!strcmp(modem,"ON");
    switch(menu("Device status",items,on?4:3,on?"BBUB":"BBU",0)){
      case 0:RUN("Battery","phone","battery");break;
      case 1:RUN("Uptime","uptime");break;
      case 2:ssh_fingerprint();break;
      case 3:RUN("Signal","phone","signal");break;
      default:return;
    }
  }
}
static void terminal(void){activity();close_lid();close_power();cooked();font_off();mode(0);puts("Type exit to return to menu.");fflush(stdout);pid_t p=fork();if(p==0){signal(SIGINT,SIG_DFL);execl("/bin/ash","ash","-i",(char*)0);_exit(127);}if(p>0)while(waitpid(p,NULL,0)<0&&errno==EINTR){}if(enter_raw()<0){ended=1;return;}open_power();open_lid();font_on();activity();if(local_console()){int configured=password_active();if(configured||(lock_options.cover&&lid_closed))lock_screen(lock_options.cover&&lid_closed?LID_CLOSE:LID_OPEN);}}
static void powerui(void) {
    const char *p[]={"Reboot","Power off","Reboot to recovery","Reboot to fastboot"};
    int i=menu("Power",p,COUNT(p),"!!>U",0);
    switch(i){
    case 0:if(confirm("Reboot?"))RUN("Reboot","reboot");break;
    case 1:if(confirm("Power off?"))RUN("Power off","poweroff");break;
    case 2:{const char *a[]={"Cancel","Yes, pick recovery"};
        /* This driver supports Fastboot only; lk2nd offers Recovery there. */
        if(menu("Recovery via Fastboot?",a,COUNT(a),"x+",0)==1)RUN("Fastboot","minimal-reboot","fastboot");
        break;}
    case 3:if(confirm("Reboot to fastboot?"))RUN("Fastboot","minimal-reboot","fastboot");break;
    default:break;
    }
}
#define NOTE_CAP 1024
#define NOTE_SLOTS 32
static int notes_directory(void) {
    struct stat st;
    if(mkdir(notes_path,0700)<0&&errno!=EEXIST)return 0;
    return lstat(notes_path,&st)==0&&S_ISDIR(st.st_mode)&&st.st_uid==geteuid()&&(st.st_mode&0777)==0700;
}
static int note_path(char path[512],int slot) {
    int n=snprintf(path,512,"%s/%02d.txt",notes_path,slot+1);return n>0&&n<512;
}
static int note_read(const char *path,char buf[NOTE_CAP]) {
    if(!private_read(path,buf,NOTE_CAP))return 0;
    for(const unsigned char *p=(unsigned char *)buf;*p;p++)if(*p<32||*p>126)return 0;
    return 1;
}
static void notes(void) {
    if(!local_console()){viewer("Notes","Available on local console.",1);return;}
    if(!notes_directory()){viewer("Notes","Note storage unavailable.",1);return;}
    while(!ended&&!gohome){
        const char *items[NOTE_SLOTS+1]={"New note"};char labels[NOTE_SLOTS][NOTE_CAP],path[512],text[NOTE_CAP];
        int slots[NOTE_SLOTS],count=0,free_slot=-1,ok=1;
        for(int j=0;j<NOTE_SLOTS;j++){
            struct stat st;if(!note_path(path,j)){ok=0;break;}
            if(lstat(path,&st)<0){if(errno!=ENOENT){ok=0;break;}if(free_slot<0)free_slot=j;continue;}
            if(!note_read(path,labels[count]))strcpy(labels[count],"[Unreadable note]");
            else if(!*labels[count])strcpy(labels[count],"[Empty note]");
            slots[count]=j;items[count+1]=labels[count];count++;
        }
        if(!ok){viewer("Notes","Unable to list notes.",1);return;}
        int i=menu("Notes",items,count+1,">",0);if(i<0)return;
        if(!i){
            if(free_slot<0){viewer("Notes","32 note limit reached.",1);continue;}
            text[0]=0;
            if(edit_buffer("New note",text,sizeof text,0,0,0,1)&&note_path(path,free_slot)&&!private_write(path,text))viewer("Notes","Unable to save note.",1);
            continue;
        }
        if(!note_path(path,slots[i-1])||!note_read(path,text)){viewer("Notes","Unable to read note.",1);continue;}
        const char *actions[]={"View","Edit","Delete"};
        int action=menu("Note",actions,COUNT(actions),">",0);
        if(action==0)viewer("Note",text,0);
        else if(action==1){if(edit_buffer("Edit note",text,sizeof text,0,0,0,1)&&!private_write(path,text))viewer("Notes","Unable to save note.",1);}
        else if(action==2&&confirm("Delete note?")&&unlink(path)<0)viewer("Notes","Unable to delete note.",1);
    }
}
#define WEB_URL_CAP 512
#define WEB_LINKS 16
#define WEB_HISTORY 8
static int web_url(const char *url) {
    if(strncmp(url,"https://",8)||!url[8])return 0;
    for(const unsigned char *p=(const unsigned char *)url;*p;p++)if(*p<=32||*p>=127)return 0;
    return strlen(url)<WEB_URL_CAP;
}
static int browser_address(char url[WEB_URL_CAP]) {
    char entry[WEB_URL_CAP]="https://";
    if(!edit_buffer("Web address",entry,sizeof entry,0,0,0,1))return 0;
    if(!web_url(entry)){viewer("Browser","Enter an HTTPS address.",1);return 0;}
    strcpy(url,entry);return 1;
}
static void browser_session(const char *initial_url) {
    char history[WEB_HISTORY][WEB_URL_CAP],out[OUTMAX];int depth=0;
    strcpy(history[0],initial_url);
    while(!ended&&!gohome){
        const char *args[]={"/usr/bin/python3","-I","-B","/usr/local/share/minibanana/browser.py",history[depth],NULL};
        bar("Browser","","Loading");line(6,"Please wait...");fflush(stdout);
        int rc=capture_as(args,NULL,out,sizeof out,1);activity();tcflush(0,TCIFLUSH);
        if(stopping||ended||gohome)return;
        char *links[WEB_LINKS],*labels[WEB_LINKS],*body=out;int n=0;
        /* Browser output is data, not commands. Validate each URL again before use. */
        if(!rc){
            while(!strncmp(body,"LINK ",5)&&n<WEB_LINKS){
                char *nl=strchr(body,'\n'),*tab=strchr(body,'\t');
                if(!nl||!tab||tab>=nl){rc=1;break;}
                *nl=0;*tab=0;
                if(!web_url(body+5)){rc=1;break;}
                links[n]=body+5;labels[n]=tab+1;n++;body=nl+1;
            }
            if(strncmp(body,"PAGE\n",5))rc=1;else body+=5;
        }
        if(rc)viewer("Browser",*out?out:"Unable to load page. Check connection and clock.",1);
        else viewer("Web page",body,0);
        while(!ended&&!gohome){
            const char *actions[]={"Open link","New address","Back page","Reload","Read page"};
            int i=menu("Browser",actions,COUNT(actions),">",0);if(i<0)return;
            if(i==4){if(!rc)viewer("Web page",body,0);else viewer("Browser","No page loaded.",1);continue;}
            if(i==3)break;
            if(i==2){if(depth){depth--;break;}viewer("Browser","No previous page.",0);continue;}
            char next[WEB_URL_CAP];
            if(i==0){
                if(rc||!n){viewer("Browser","No HTTPS links available.",0);continue;}
                const char *items[WEB_LINKS];for(int j=0;j<n;j++)items[j]=*labels[j]?labels[j]:links[j];
                int pick=menu("Choose link",items,n,">",0);if(pick<0)continue;strcpy(next,links[pick]);
            }else if(!browser_address(next))continue;
            if(depth==WEB_HISTORY-1){memmove(history,history+1,(WEB_HISTORY-1)*WEB_URL_CAP);depth--;}
            strcpy(history[++depth],next);break;
        }
    }
}
static void browser(void) {
    if(!local_console()){viewer("Browser","Available on local console.",1);return;}
    const char *items[]={"Enter URL","Google"};
    while(!ended&&!gohome){
        char url[WEB_URL_CAP];
        int i=menu("Browser",items,COUNT(items),">G",0);
        if(i<0)return;
        if(i==0){if(!browser_address(url))continue;}
        else strcpy(url,"https://www.google.com");
        browser_session(url);
    }
}
int main(void){
#ifdef MINIMAL_TUI_TEST
    const char *test_path=getenv("MINIMAL_TEST_PASSWORD_FILE");if(test_path)password_path=test_path;
    test_path=getenv("MINIMAL_TEST_BRIGHTNESS_FILE");if(test_path)brightness_path=test_path;
    test_path=getenv("MINIMAL_TEST_MAX_BRIGHTNESS_FILE");if(test_path)max_brightness_path=test_path;
    test_path=getenv("MINIMAL_TEST_DISPLAY_FILE");if(test_path)display_path=test_path;
    test_path=getenv("MINIMAL_TEST_NOTES_DIR");if(test_path)notes_path=test_path;
#endif
    const char *override=getenv("MINIMAL_KEYPAD_MODE_FILE");if(override&&*override)statepath=override;override=getenv("MINIMAL_NOTIFICATION_FILE");if(override&&*override)notifyfile=override;if(enter_raw()<0){fprintf(stderr,"TUI requires a terminal.\n");return 1;}atexit(cleanup);signal(SIGTERM,stop);signal(SIGHUP,stop);signal(SIGINT,SIG_IGN);open_power();open_lid();font_on();load_display();activity();int initial=1;while(!ended&&!stopping){gohome=0;refresh_modem();refresh_wifi();snprintf(sim_header,sizeof sim_header,"1:%s 2:%s",sim_status[0],sim_status[1]);if(initial){initial=0;if(local_console()){int configured=password_active();if(configured||(lock_options.cover&&lid_closed))lock_screen(lock_options.cover&&lid_closed?LID_CLOSE:LID_OPEN);}if(ended||stopping)break;}char m[32];snprintf(m,sizeof m,"Modem [%s]",modem);const char *a[]={"Phone","Messages","Contacts","Connectivity",m,"Device status","Settings","Terminal","Power","Notes","Browser"};switch(menu(sim_header,a,COUNT(a),"P@CW#B*S!NG",1)){case 0:phoneui();break;case 1:messages();break;case 2:contacts();break;case 3:connectivity();break;case 4:modemui();break;case 5:device_status();break;case 6:settings();break;case 7:terminal();break;case 8:powerui();break;case 9:notes();break;case 10:browser();break;default:break;}}return 0;}
