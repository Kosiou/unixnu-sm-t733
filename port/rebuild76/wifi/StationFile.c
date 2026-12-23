// Fixed path, default read-only libext2fs. There is no device write interface.
// Only the short text file is returned. Metadata is discarded with the filesystem.
#include <stdint.h>
#include <string.h>
#include <errno.h>
#include <ext2fs/ext2fs.h>

typedef int (*reader)(uint64_t,unsigned,void *);
static struct struct_io_manager manager;
static struct struct_io_channel channel;
static reader fetch;
static errcode_t start(const char *name,int flags,io_channel *out){
    if(flags&IO_FLAG_RW || strcmp(name,"station"))return EINVAL;
    channel=(struct struct_io_channel){.magic=EXT2_ET_MAGIC_IO_CHANNEL,.manager=&manager,
        .name="station",.block_size=1024,.refcount=1};
    *out=&channel;
    return 0;
}
static errcode_t finish(io_channel c){return c==&channel?0:EINVAL;}
static errcode_t size(io_channel c,int n){
    if(n!=1024 && n!=2048 && n!=4096)return EINVAL;
    c->block_size=n;
    return 0;
}
static errcode_t blocks(io_channel c,unsigned long long pos,int count,void *dest){
    if(!fetch || !dest || count<-16384 || count>16 || !count || pos>UINT32_MAX)return EINVAL;
    const unsigned n=count<0?(unsigned)-count:(unsigned)(count*c->block_size);
    return fetch(pos*c->block_size,n,dest)?0:EIO;
}
static errcode_t small(io_channel c,unsigned long pos,int count,void *dest){
    return blocks(c,pos,count,dest);
}
static struct struct_io_manager manager={
    .magic=EXT2_ET_MAGIC_IO_MANAGER,.name="readonly",.open=start,.close=finish,
    .set_blksize=size,.read_blk=small,.read_blk64=blocks,.flush=finish
};
int station_file(reader read_once,uint64_t limit,unsigned char dst[20]){
    if(fetch || !read_once || !dst)return -1;
    ext2_filsys fs=NULL;
    ext2_file_t file=NULL;
    ext2_ino_t dir,ino;
    struct ext2_inode node;
    int result=-1;
    unsigned got=0;
    fetch=read_once;
    if(ext2fs_open("station",EXT2_FLAG_64BITS,0,0,&manager,&fs))goto done;
    if(fs->super->s_state!=EXT2_VALID_FS || ext2fs_has_feature_journal_needs_recovery(fs->super) ||
       ext2fs_blocks_count(fs->super)>limit/fs->blocksize ||
       ext2fs_lookup(fs,EXT2_ROOT_INO,"wifi",4,NULL,&dir) ||
       ext2fs_read_inode(fs,dir,&node) || !LINUX_S_ISDIR(node.i_mode) ||
       ext2fs_lookup(fs,dir,".mac.info",9,NULL,&ino) ||
       ext2fs_read_inode(fs,ino,&node) || !LINUX_S_ISREG(node.i_mode) ||
       node.i_links_count!=1 || EXT2_I_SIZE(&node)<17 || EXT2_I_SIZE(&node)>19 ||
       ext2fs_file_open(fs,ino,0,&file) || ext2fs_file_read(file,dst,20,&got) ||
       got!=EXT2_I_SIZE(&node))goto done;
    result=(int)got;
done:
    if(file && ext2fs_file_close(file))result=-1;
    if(fs)ext2fs_free(fs);
    fetch=NULL;
    return result;
}
