#define main tui_main
#include "../src/tui.c"
#undef main
#include <assert.h>
#include <stdarg.h>
static volatile unsigned test_height=18, test_width=10, test_count=512;
static unsigned char test_data[65536];
static volatile int reject, malformed;
int __wrap_isatty(int fd){return fd==1;}
FILE *__wrap_popen(const char *cmd,const char *mode){
    (void)mode; assert(strstr(cmd,"ter-112n.psf.gz"));
    FILE *f=tmpfile();assert(f);unsigned char header[]={0x36,0x04,0,12};
    if(malformed)header[0]=0;
    assert(fwrite(header,1,sizeof header,f)==sizeof header);
    for(int i=0;i<256*12;i++)fputc(0x5a,f);
    rewind(f);return f;
}
int __wrap_pclose(FILE *f){return fclose(f);}
int __wrap_ioctl(int fd,unsigned long req,...){
    assert(fd==1&&req==KDFONTOP);va_list ap;va_start(ap,req);struct console_font_op *f=va_arg(ap,struct console_font_op*);va_end(ap);
    if(f->op==KD_FONT_OP_GET){f->width=test_width;f->height=test_height;f->charcount=test_count;memcpy(f->data,test_data,test_count*((test_width+7)/8)*32);return 0;}
    assert(f->op==KD_FONT_OP_SET);if(reject)return -1;
    test_width=f->width;test_height=f->height;test_count=f->charcount;memcpy(test_data,f->data,test_count*((test_width+7)/8)*32);return 0;
}
int main(void){
    memset(test_data,0x67,sizeof test_data);font_changed=1;
    malformed=1;compact_on();assert(!compact_active&&test_height==18);
    malformed=0;reject=1;compact_on();assert(!compact_active&&test_height==18);
    reject=0;compact_on();assert(compact_active&&test_height==12&&test_count==512&&test_data[0]==0x5a&&test_data[256*32]==0);
    compact_off();assert(!compact_active&&test_height==18&&test_width==10&&test_data[0]==0x67&&test_data[32767]==0x67);
    compact_on();assert(compact_active&&test_height==12);compact_off();assert(!compact_active&&test_height==18);
    puts("PASS: compact PSF load, invalid-font fallback, rejected ioctl, map-size preservation and exact menu font restoration (mocked).");
}
