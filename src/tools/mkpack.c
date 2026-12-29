/* mkpack <list> <out.pak> : list lines = kind hash w h ow oh sharp.raw(BGRA) original.raw(16-bit) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "../ayapi/hdpack.h"
static void *rd(const char *p, size_t n){FILE *f=fopen(p,"rb");void *b=malloc(n);if(!f||fread(b,1,n,f)!=n){fprintf(stderr,"read %s\n",p);exit(1);}fclose(f);return b;}
int main(int c,char **v)
{
    static HPENT e[1024];static uint8_t *dat[1024];int n=0,i;char k,a[512],b[512];unsigned hh;int w,h,ow,oh;
    FILE *l=fopen(v[1],"r"),*o;uint32_t hd[2],off;
    while(fscanf(l," %c %x %d %d %d %d %511s %511s",&k,&hh,&w,&h,&ow,&oh,a,b)==8){
        uint8_t *s=rd(a,(size_t)w*h*4),*r=malloc((size_t)w*h*4),*f=malloc((size_t)(w*4+1)*h),*z;uint16_t *g=rd(b,(size_t)ow*oh*2);
        uint64_t key[2];int x,y,t;uLongf zl;int W=w*4;
        for(y=0;y<h;y++){hp_base_row(g,ow,oh,w,h,y,r+y*W);for(x=0;x<W;x++)r[y*W+x]=s[y*W+x]-r[y*W+x];}
        for(y=0;y<h;y++){long best=1L<<30;uint8_t *q=f+y*(W+1),*tmp=malloc(W);
            for(t=0;t<5;t++){long sum=0;for(x=0;x<W;x++){int A=x>3?r[y*W+x-4]:0,B=y?r[(y-1)*W+x]:0,C=x>3&&y?r[(y-1)*W+x-4]:0;
                int p=t==0?0:t==1?A:t==2?B:t==3?(A+B)/2:hp_paeth(A,B,C);tmp[x]=r[y*W+x]-p;sum+=abs((int8_t)tmp[x]);}
                if(sum<best){best=sum;q[0]=t;memcpy(q+1,tmp,W);}}
            free(tmp);}
        zl=compressBound((uLong)(W+1)*h);z=malloc(zl);compress2(z,&zl,f,(uLong)(W+1)*h,9);
        hp_key(g,ow*oh,key);hp_scramble(z,zl,key);
        e[n].kind=k;e[n].hash=hh;e[n].w=w;e[n].h=h;e[n].ow=ow;e[n].oh=oh;e[n].len=zl;dat[n++]=z;free(s);free(r);free(f);free(g);
    }
    off=8+n*sizeof(HPENT);for(i=0;i<n;i++){e[i].off=off;off+=e[i].len;}
    o=fopen(v[2],"wb");hd[0]=HP_MAGIC;hd[1]=n;fwrite(hd,4,2,o);fwrite(e,sizeof(HPENT),n,o);for(i=0;i<n;i++)fwrite(dat[i],1,e[i].len,o);fclose(o);
    printf("%d pictures, %u bytes\n",n,off);return 0;
}
