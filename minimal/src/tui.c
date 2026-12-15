/* SPDX-License-Identifier: MIT
 * Small Linux VT UI. No shell interpolation of user input and no GUI stack.
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/kd.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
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
static struct termios saved;
static int raw, rows=40, cols=30, icons, font_changed, gohome, ended;
static volatile sig_atomic_t stopping;
static char modem[16]="UNKNOWN", signalpct[8]="--";
static char shown[128];
static unsigned char oldfont[65536], newfont[65536];
static struct console_font_op font;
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
 {0x18,0x3c,0x18,0x5a,0x5a,0x3c,0x18,0x18} /* USB */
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
/* One console cell per glyph, with an equally wide ASCII fallback. */
static void icon(char mark) {
    static const char marks[]="P@CW#B*S!>+xU";
    const char *p=strchr(marks,mark);
    int n=p&&*p?(int)(p-marks)+1:10;
    if(icons) printf("\xef\x80%c",0x80+n); /* U+F001..F00D */
    else putchar(marks[n-1]);
}
static void cooked(void) { if(raw) { tcsetattr(0,TCSAFLUSH,&saved); raw=0; } printf("\033[0m\033[?25h\033[2J\033[H"); fflush(stdout); }
static int enter_raw(void) {
    struct termios t; if(tcgetattr(0,&saved)<0) return -1; t=saved;
    t.c_lflag &= ~(ICANON|ECHO|ISIG|IEXTEN); t.c_iflag &= ~(IXON|ICRNL|INLCR|IGNCR); t.c_cc[VMIN]=0; t.c_cc[VTIME]=0;
    if(tcsetattr(0,TCSAFLUSH,&t)<0) return -1;
    raw=1; printf("\033%%G\033[?25l"); return 0;
}
static void cleanup(void) { cooked(); font_off(); }
static void size(void) { struct winsize w; if(ioctl(1,TIOCGWINSZ,&w)==0 && w.ws_col>=20 && w.ws_row>=10) { cols=w.ws_col; rows=w.ws_row; } }
static void pos(int r,int c) { printf("\033[%d;%dH",r,c); }
static void safe(const char *s,int max) { for(int i=0;s[i] && i<max;i++){ unsigned char c=(unsigned char)s[i]; putchar(c>=32&&c<=126?c:'?'); } }
static void line(int r,const char *s) { pos(r,1); printf("\033[K"); safe(s,cols-1); }
static void statusline(char *temp,size_t n) {
    char battery[12]="?", wifi[16]="", input[12]="?", date[12]="", note[12]="";
    glob_t g={0}; if(!glob("/sys/class/power_supply/*/capacity",0,NULL,&g) && g.gl_pathc) readword(g.gl_pathv[0],battery,sizeof battery); globfree(&g);
    readword("/sys/class/net/wlan0/operstate",wifi,sizeof wifi); readword(statepath,input,sizeof input); readword(notifyfile,note,sizeof note);
    time_t now=time(NULL); struct tm *tm=localtime(&now); if(tm) strftime(date,sizeof date,"%H:%M",tm);
    snprintf(temp,n,"%s %s%% %s W%s S%s%s%s",input,battery,date,!strcmp(wifi,"up")?"+":"-",signalpct,*note?" ":"",note);
}
static void bar(const char *title,const char *left,const char *right) {
    size(); printf("\033[0;32;40m\033[2J\033[H\033[?25l");
    statusline(shown,sizeof shown); line(1,shown);
    pos(2,1); for(int i=0;i<cols-1;i++) putchar('-');
    line(3,title); pos(4,1); for(int i=0;i<cols-1;i++) putchar('-');
    pos(rows-1,1); for(int i=0;i<cols-1;i++) putchar('-');
    pos(rows,1); printf("\033[7m"); safe(left,cols/2); pos(rows,cols-(int)strlen(right)); safe(right,cols/2); printf("\033[0;32;40m");
}
static int readbyte(int ms) { struct pollfd p={.fd=0,.events=POLLIN}; int n=poll(&p,1,ms); if(stopping) return END; if(n<0) return errno==EINTR?TICK:END; if(!n) return TICK; unsigned char c; return read(0,&c,1)==1?c:END; }
static int key(void) {
    int c; for(;;){c=readbyte(300);if(c!=TICK)break;char now[128];statusline(now,sizeof now);if(strcmp(now,shown))return TICK;} if(c==27) { int a=readbyte(35); if(a!='[' && a!='O') return BACK; int b=readbyte(35); switch(b){case 'A':return UP;case 'B':return DOWN;case 'C':return RIGHT;case 'D':return LEFT;default:return TICK;} }
    if(c==3) {gohome=1;return HOME;} if(c==END){ended=1;return END;} if(c=='\r'||c=='\n'||c=='\t') return OK; return c;
}
static int cancel(int c) { return c==BACK||c==HOME||c==END; }
/* Capture bounded output while draining the pipe; no untrusted terminal escape sequences. */
static int capture(const char *const args[],const char *input,char *out,size_t len) {
    out[0]=0; int p[2]; if(pipe(p)<0){snprintf(out,len,"Cannot start operation.");return -1;}
    int in[2]; if(pipe(in)<0){close(p[0]);close(p[1]);return -1;}
    /* All input fields are <=1023 bytes, below Linux PIPE_BUF. */
    if(input && (strlen(input)>1023 || write(in[1],input,strlen(input))!=(ssize_t)strlen(input) || write(in[1],"\n",1)!=1)){close(in[0]);close(in[1]);close(p[0]);close(p[1]);return -1;}
    close(in[1]);
    pid_t child=fork(); if(child==0){dup2(in[0],0);dup2(p[1],1);dup2(p[1],2);close(p[0]);close(p[1]);close(in[0]);execvp(args[0],(char *const*)args);_exit(127);}
    close(in[0]);close(p[1]); size_t used=0; out[0]=0; if(child<0){close(p[0]);return -1;}
    char chunk[512]; ssize_t n; while((n=read(p[0],chunk,sizeof chunk))!=0){if(n<0){if(errno==EINTR)continue;break;} for(ssize_t i=0;i<n;i++) if(used+1<len) out[used++]=chunk[i]?chunk[i]:'?';} close(p[0]);out[used]=0;
    int status=0; pid_t w; do{w=waitpid(child,&status,0);}while(w<0&&errno==EINTR);return w>0&&WIFEXITED(status)?WEXITSTATUS(status):-1;
}
static void refresh_modem(void) { char b[64]; const char *a[]={"minimal-modem","status",NULL}; if(capture(a,NULL,b,sizeof b)==0){b[strcspn(b,"\r\n")]=0; if(!strcmp(b,"ON")||!strcmp(b,"OFF")||!strcmp(b,"PARTIAL")) snprintf(modem,sizeof modem,"%.15s",b);else strcpy(modem,"UNKNOWN");}else strcpy(modem,"UNKNOWN");
    strcpy(signalpct,"--"); if(!strcmp(modem,"ON")){char v[2048];const char *q[]={"phone","signal",NULL};if(capture(q,NULL,v,sizeof v)==0){char *p=strstr(v,"signal-quality.value");if(p&&(p=strchr(p,':'))){char *end;long x=strtol(p+1,&end,10);if(end!=p+1&&x>=0&&x<=100)snprintf(signalpct,sizeof signalpct,"%ld",x);}}}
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
static void operation(const char *title,const char *const args[],const char *input) {char out[OUTMAX];bar(title,"","Working");line(6,"Please wait...");fflush(stdout);int rc=capture(args,input,out,sizeof out);tcflush(0,TCIFLUSH);viewer(title,*out?out:rc?"Unable to complete.":"Done.",rc!=0);}
#define RUN(title,...) do{const char *a[]={__VA_ARGS__,NULL};operation(title,a,NULL);}while(0)
static int edit(const char *title,char *buf,size_t cap,int numeric,int secret) {
    size_t len=0,at=0;buf[0]=0;mode(numeric);
    for(;;){if(stopping||ended||gohome)return 0;bar(title,"OK","Back");line(5,"# Mode   Down: delete");line(6,"Left/Right  Up: symbols");size_t width=(size_t)(cols-2), room=(size_t)(rows-10);if(room<1)room=1;
        size_t first=at/width>=room?(at/width-room+1)*width:0;for(size_t i=first;i<=len&&i<first+room*width;i++){pos(8+(int)((i-first)/width),1+(int)((i-first)%width));if(i==at)printf("\033[7m");putchar(i==len?' ':secret?'*':buf[i]);if(i==at)printf("\033[0;32;40m");}fflush(stdout);
        int c=key();if(cancel(c))return 0;if(c==OK)return len>0||secret;
        if(c==UP){const char *symbols[]={"+", "*", "#", "@", ".", ",", "?", "!", "-", "_", "/", "Space"};const char values[]="+*#@.,?!-_/ ";int k=menu("Symbols",symbols,COUNT(symbols),">",0);mode(numeric);c=k>=0?values[k]:TICK;}
        if(c==LEFT&&at>0)at--;else if(c==RIGHT&&at<len)at++;else if((c==127||c==8||c==DOWN)&&at>0){memmove(buf+at-1,buf+at,len-at+1);at--;len--;}else if(c>=32&&c<=126&&len+1<cap){memmove(buf+at+1,buf+at,len-at+1);buf[at++]=(char)c;len++;}}
}
static int confirm(const char *title) {const char *a[]={"Cancel","Yes"};return menu(title,a,2,"x+",0)==1;}
static int cellular(void) {refresh_modem();if(!strcmp(modem,"ON"))return 1;viewer("Modem","Turn on modem from main menu.",0);return 0;}
static void network(void){const char *a[]={"Status","Scan operators","Select operator","Auto registration","Enable radio","Disable radio","Radio mode"};char b[128];while(!gohome&&!ended){switch(menu("Network",a,COUNT(a),"B#>++x*",0)){case 0:RUN("Network","phone","network","status");break;case 1:RUN("Operators","phone","network","scan");break;case 2:if(edit("MCCMNC",b,sizeof b,1,0))RUN("Operator","phone","network","select",b);break;case 3:RUN("Network","phone","network","auto");break;case 4:RUN("Network","phone","network","on");break;case 5:RUN("Network","phone","network","off");break;case 6:{const char *r[]={"2G","3G","4G","2G/3G","Auto"},*v[]={"2g","3g","4g","2g3g","auto"};int i=menu("Radio mode",r,5,"#",0);if(i>=0)RUN("Radio mode","phone","network","mode",v[i]);break;}default:return;}}}
static void data(void){const char *a[]={"Connect","Disconnect","Status"};char b[128];while(!gohome&&!ended){switch(menu("Mobile data",a,3,"+xB",0)){case 0:if(edit("APN",b,sizeof b,0,0))RUN("Data","phone","data","on",b);break;case 1:RUN("Data","phone","data","off");break;case 2:RUN("Data","phone","data","status");break;default:return;}}}
static void clear_notice(const char *expected);
static void phoneui(void){clear_notice("CALL");const char *a[]={"Dial number","Active calls","Answer call","Hang up","Network","Mobile data"};char b[128];while(!gohome&&!ended){int i=menu("Phone",a,6,"PPPx##",0);if(i<0)return;if(!cellular())continue;switch(i){case 0:if(edit("Phone number",b,sizeof b,1,0)&&confirm("Place call?"))RUN("Call","phone","call",b);break;case 1:RUN("Calls","phone","calls");break;case 2:if(edit("Call ID",b,sizeof b,1,0))RUN("Answer","phone","answer",b);break;case 3:if(edit("Call ID",b,sizeof b,1,0))RUN("Hang up","phone","hangup",b);break;case 4:network();break;case 5:data();break;}}}
static void clear_notice(const char *expected){char note[12]="";readword(notifyfile,note,sizeof note);if(!strcmp(note,expected))unlink(notifyfile);}
static void messages(void){clear_notice("SMS");const char *a[]={"Inbox","Read message","New message"};char b[128],msg[1024];while(!gohome&&!ended){int i=menu("Messages",a,3,"@@+",0);if(i<0)return;if(!cellular())continue;switch(i){case 0:RUN("Inbox","phone","inbox");break;case 1:if(edit("Message ID",b,sizeof b,1,0))RUN("Message","phone","inbox",b);break;case 2:if(edit("Recipient",b,sizeof b,1,0)&&edit("Message",msg,sizeof msg,0,0)&&confirm("Send message?")){const char *v[]={"phone","sms",b,NULL};operation("Send message",v,msg);}break;}}}
static void contacts(void){const char *a[]={"List contacts","Add contact","Find contact"};char b[128],name[128];while(!gohome&&!ended){switch(menu("Contacts",a,3,"C+C",0)){case 0:RUN("Contacts","phone","contacts","list");break;case 1:if(edit("Name",name,sizeof name,0,0)&&edit("Number",b,sizeof b,1,0))RUN("Save contact","phone","contacts","add",name,b);break;case 2:if(edit("Find name",b,sizeof b,0,0))RUN("Contacts","phone","contacts","find",b);break;default:return;}}}
static void wifi_connect(const char *ssid){char pass[128];if(edit("Password (empty=open)",pass,sizeof pass,0,1)){const char *v[]={"phone","wifi","connect-stdin",ssid,NULL};operation("Connect WLAN",v,pass);memset(pass,0,sizeof pass);}}
static void wifi_scan(void){char out[OUTMAX], names[64][128];const char *items[64];int n=0;const char *v[]={"nmcli","-t","-e","yes","-f","SSID","device","wifi","list","--rescan","yes","ifname","wlan0",NULL};bar("WLAN scan","","Working");line(6,"Scanning networks...");fflush(stdout);int rc=capture(v,NULL,out,sizeof out);tcflush(0,TCIFLUSH);if(rc){viewer("WLAN scan",*out?out:"Scan failed.",1);return;}
    char *save=NULL;for(char *p=strtok_r(out,"\n",&save);p&&n<64;p=strtok_r(NULL,"\n",&save)){char b[128];size_t j=0;while(*p&&j<sizeof b-1){if(*p=='\\'&&p[1])p++;b[j++]=*p++;}b[j]=0;if(!j||*p)continue;int found=0;for(int i=0;i<n;i++)if(!strcmp(b,names[i]))found=1;if(!found){strcpy(names[n],b);items[n]=names[n];n++;}}
    if(!n){viewer("WLAN scan","No visible networks found.",0);return;}int i=menu("Choose network",items,n,"W",0);if(i>=0)wifi_connect(names[i]);}
static void wifi(void){const char *a[]={"Scan networks","Connect manually","Disconnect","Status","WLAN on","WLAN off"};char b[128];while(!gohome&&!ended){switch(menu("WLAN",a,6,"WWxB+x",0)){case 0:wifi_scan();break;case 1:if(edit("Network name",b,sizeof b,0,0))wifi_connect(b);break;case 2:RUN("WLAN","phone","wifi","disconnect");break;case 3:RUN("WLAN","phone","wifi","status");break;case 4:RUN("WLAN","phone","wifi","on");break;case 5:RUN("WLAN","phone","wifi","off");break;default:return;}}}
static void sharing(const char *title,const char *type,int ap){
    const char *a[]={"Start sharing","Stop sharing","Sharing status"};char ssid[33],pass[64];
    while(!gohome&&!ended){switch(menu(title,a,3,"+xB",0)){
    case 0:if(ap){if(!strcmp(type,"mobile")&&!cellular())break;if(!edit("Hotspot name",ssid,sizeof ssid,0,0)||!edit("Password (8-63 chars)",pass,sizeof pass,0,1))break;if(!confirm("Start hotspot?")){memset(pass,0,sizeof pass);break;}const char *v[]={"minimal-sharing",type,ssid,NULL};operation(title,v,pass);memset(pass,0,sizeof pass);}else if(confirm("Enable USB sharing?"))RUN(title,"minimal-sharing","usb");break;
    case 1:if(confirm("Stop sharing?"))RUN(title,"minimal-sharing","off");break;
    case 2:RUN(title,"minimal-sharing","status");break;default:return;}}
}
static void connectivity(void){const char *a[]={"WLAN networks","Mobile hotspot","WLAN repeater","USB tethering","Connection status"};while(!gohome&&!ended){switch(menu("Connectivity",a,5,"W#WUB",0)){case 0:wifi();break;case 1:sharing("Mobile hotspot","mobile",1);break;case 2:sharing("WLAN repeater","repeater",1);break;case 3:sharing("USB tethering","usb",0);break;case 4:RUN("Sharing status","minimal-sharing","status");break;default:return;}}}
static void terminal(void){cooked();font_off();mode(0);puts("Type exit to return to menu.");fflush(stdout);pid_t p=fork();if(p==0){signal(SIGINT,SIG_DFL);execl("/bin/ash","ash","-i",(char*)0);_exit(127);}if(p>0)while(waitpid(p,NULL,0)<0&&errno==EINTR){}if(enter_raw()<0){ended=1;return;}font_on();}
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
int main(void){const char *override=getenv("MINIMAL_KEYPAD_MODE_FILE");if(override&&*override)statepath=override;override=getenv("MINIMAL_NOTIFICATION_FILE");if(override&&*override)notifyfile=override;if(enter_raw()<0){fprintf(stderr,"TUI requires a terminal.\n");return 1;}atexit(cleanup);signal(SIGTERM,stop);signal(SIGHUP,stop);signal(SIGINT,SIG_IGN);font_on();while(!ended&&!stopping){gohome=0;refresh_modem();char m[32];snprintf(m,sizeof m,"Modem [%s]",modem);const char *a[]={"Phone","Messages","Contacts","Connectivity",m,"Device status","Settings","Terminal","Power"};switch(menu("MiniBanana OS",a,9,"P@CW#B*S!",1)){case 0:phoneui();break;case 1:messages();break;case 2:contacts();break;case 3:connectivity();break;case 4:if(confirm("Toggle modem?"))RUN("Modem","minimal-modem","toggle");break;case 5:RUN("Battery","phone","battery");RUN("Uptime","uptime");if(!strcmp(modem,"ON")&&!gohome&&!ended)RUN("Signal","phone","signal");break;case 6:viewer("Keypad help","D-pad: move / OK\nLeft softkey: select\nRight softkey: back\nCall key: home\n# switches abc/ABC/123/Abc\nDown deletes in editor\nUp: symbols in editor\n1 punctuation, * asterisk\n0 back in menus\nTerminal: exit returns",0);break;case 7:terminal();break;case 8:powerui();break;default:break;}}return 0;}
