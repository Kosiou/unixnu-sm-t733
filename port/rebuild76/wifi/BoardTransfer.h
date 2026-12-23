// QMI WLFW_BDF_DOWNLOAD. Offline serializer for the two Samsung input types.
// Never infer antenna selection from the number of files in the directory.
#pragma once
namespace t733 {
struct BoardTransfer {
    using Byte=unsigned char;
    enum class File:unsigned {Board=1,Regdb=4};
    static constexpr unsigned segment=6144,overhead=45;
    static const char *filename(unsigned board,unsigned antenna){
        if(board!=255)return nullptr;
        switch(antenna){
        case 0:return "bdwlan.elf";
        case 1:return "bdwlan.elf1";
        case 2:return "bdwlan.elf2";
        case 10:return "bdwlan.elf10";
        default:return nullptr;
        }
    }
    unsigned offset=0,seq=0,pending=0,transaction=0;
    bool failed=false;
    const Byte *data;
    const unsigned length,board;
    const File type;
    BoardTransfer(const Byte *src,unsigned size,unsigned id,File kind):
        data(src),length(size),board(id),type(kind){}
    bool finished()const{return offset && offset==length && !failed && !pending;}
    unsigned encode(Byte *buf,unsigned capacity,unsigned txn){
        if(!buf || !data || failed || pending || offset>=length || !txn || txn>65535 ||
           txn<=transaction || board!=255 ||
           !((type==File::Board && length==59900) || (type==File::Regdb && length==24278)))return 0;
        const unsigned remaining=length-offset,n=remaining<segment?remaining:segment;
        if(capacity<overhead+n)return 0;
        unsigned i=0;
        auto emit=[&](unsigned x,unsigned k){for(unsigned b=0;b<k;++b)buf[i++]=Byte(x>>(8*b));};
        auto field=[&](unsigned tag,unsigned k,unsigned v){emit(tag,1);emit(k,2);emit(v,k);};
        emit(0,1);emit(txn,2);emit(0x25,2);emit(n+overhead-7,2);
        field(1,1,1);field(16,4,board);field(17,4,remaining);field(18,4,seq);
        emit(19,1);emit(n+2,2);emit(n,2);
        for(unsigned j=0;j<n;++j)buf[i++]=data[offset+j];
        field(20,1,n==remaining);field(21,1,unsigned(type));
        pending=n;transaction=txn;
        return i;
    }
    bool acknowledge(const Byte *p,unsigned n){
        // Samsung's response may include an additional 8-byte host_bdf_data.
        if(failed || !pending || !p || (n!=14 && n!=25) || p[0]!=2 ||
           (p[1]+256u*p[2])!=transaction || p[3]!=0x25 || p[4] ||
           p[5]!=n-7 || p[6]){failed=true;return false;}
        bool result=false,extra=false;
        for(unsigned i=7;i<n;){
            if(n-i<3 || p[i+2] || p[i+1]>n-i-3){failed=true;return false;}
            unsigned tag=p[i],len=p[i+1];i+=3;
            if(tag==2 && len==4 && !result && !p[i] && !p[i+1] && !p[i+2] && !p[i+3])
                result=true;
            else if(tag==16 && len==8 && !extra)extra=true;
            else {failed=true;return false;}
            i+=len;
        }
        if(!result){failed=true;return false;}
        offset+=pending;pending=0;++seq;return true;
    }
};
}
