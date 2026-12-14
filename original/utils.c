#define _GNU_SOURCE
#include "utils.h"

#include <errno.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>

#define HAS_FLAG(x, f) !(~(x) & f)
#define ROUND_UP(x, multiple) ((((x) + (multiple) - 1) / (multiple)) * (multiple))
// used when the kernel or the file system does not report the O_DIRECT alignment
#define FALLBACK_DIRECT_IO_ALIGNMENT 4096
// largest write: the buffer is not as large as an array, so it does not add an array to the memory used
#define MAX_DIRECT_IO_WRITE (64*1024*1024)


// the alignment the system requires for O_DIRECT writes to the file


static int direct_io_alignment(int fd, size_t* alignment){
#ifdef STATX_DIOALIGN
    struct statx stx;
    if(statx(fd, "", AT_EMPTY_PATH, STATX_DIOALIGN, &stx) != 0){
        return errno;
    }
    if(!HAS_FLAG(stx.stx_mask, STATX_DIOALIGN) || stx.stx_dio_mem_align == 0){
        return -1;
    }
    const size_t memory_alignment = stx.stx_dio_mem_align, offset_alignment = stx.stx_dio_offset_align;
    *alignment = memory_alignment > offset_alignment ? memory_alignment : offset_alignment;
    return 0;
#else
    (void) fd; (void) alignment;
    return -1;
#endif
}


// opens the binary file: O_DIRECT, the data does not pass through the page cache, and it needs aligned writes.
// O_DSYNC is not used, the file is synced once by SyncSliceFile. if the file system refuses O_DIRECT (tmpfs, some NFS),
// opens it without and reports it with *direct = 0


static int open_direct_file(const char* path, int* fd, int* direct){
    const int flags = O_WRONLY | O_CREAT | O_TRUNC;
    const mode_t permissions = S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH;
    if((*fd = open(path, flags | O_DIRECT, permissions)) != -1){
        *direct = 1;
        return 0;
    }
    if(errno != EINVAL){
        return errno;
    }
    if((*fd = open(path, flags, permissions)) == -1){
        return errno;
    }
    *direct = 0;
    return 0;
}


static void io_fail(const char* what, SlicePtr p, int err){
    printf("Failed to %s %s: %s; execution halted\n", what, p->fNameBinary, strerror(err));
    exit(-1);
}


// writes n bytes of src (aligned address and size) at offset of the binary file


static void pwrite_all(SlicePtr p, const void* src, size_t n, size_t offset){
    size_t written = 0;
    while(written < n){
        const ssize_t result = pwrite(p->fdBinary, (const char*) src + written, n - written, offset + written);
        if(result == -1){
            if(errno == EINTR){
                continue;
            }
            io_fail("write", p, errno);
        }
        written += result;
    }
}


// appends n bytes to the binary file: they are copied to the aligned buffer, which is written each time it is full


static void AppendSliceBytes(SlicePtr p, const void* src, size_t n){
    p->bytes += n;
    while(n > 0){
        size_t chunk = p->bufferSize - p->bufferFill;
        if(chunk > n){
            chunk = n;
        }
        memcpy((char*) p->buffer + p->bufferFill, src, chunk);
        p->bufferFill += chunk;
        src = (const char*) src + chunk;
        n -= chunk;
        // bufferSize is a multiple of the alignment
        if(p->bufferFill == p->bufferSize){
            pwrite_all(p, p->buffer, p->bufferSize, p->offset);
            p->offset += p->bufferSize;
            p->bufferFill = 0;
        }
    }
}


// end of a frame: writes the aligned part of the buffer, the rest (less than the alignment)
// is moved to its start and goes with the next frame, so no padding is left between frames


static void EndSliceFrame(SlicePtr p){
    const size_t aligned = (p->bufferFill / p->alignment) * p->alignment;
    if(aligned == 0){
        return;
    }
    pwrite_all(p, p->buffer, aligned, p->offset);
    p->offset += aligned;
    p->bufferFill -= aligned;
    memmove(p->buffer, (char*) p->buffer + aligned, p->bufferFill);
}


// DumpFieldToFile: dumps array into a file using RFS format


void DumpFieldToFile(int sx, int sy, int sz,
		     int ixStart, int ixEnd,
		     int iyStart, int iyEnd,
		     int izStart, int izEnd,
		     float d1, float d2, float d3,
		     float *arrP, char *fName) {

//PPL  int ix, iy, iz;
  int iy, iz;
  
  // header and binary file names
  
  char fNameHeader[128];
  strcpy(fNameHeader,fName);
  strcat(fNameHeader,".rsf");
  char fNameBinary[128];
  strcpy(fNameBinary,fNameHeader);
  strcat(fNameBinary,"@");

  // create header file in rsf format
  
  FILE *fp;
  fp=fopen(fNameHeader, "w+");
  fprintf(fp,"in=\"%s\"\n", fNameBinary);
  fprintf(fp,"data_format=\"native_float\"\n");
  fprintf(fp,"esize=%lu\n", sizeof(float)); 
  fprintf(fp,"n1=%d\n",ixEnd-ixStart+1);
  fprintf(fp,"d1=%f\n",d1);
  fprintf(fp,"n2=%d\n",iyEnd-iyStart+1);
  fprintf(fp,"d2=%f\n",d2);
  fprintf(fp,"n3=%d\n",izEnd-izStart+1);
  fprintf(fp,"d3=%f\n",d3);
  fclose(fp);

  // create binary file
  
  fp=fopen(fNameBinary, "w+b");
  for (iz=izStart; iz<=izEnd; iz++)
    for (iy=iyStart; iy<=iyEnd; iy++) 
      fwrite((void *) (arrP +ind(ixStart,iy,iz)), sizeof(float), ixEnd-ixStart+1, fp);
  fclose(fp);
  int fsize=(ixEnd-ixStart+1)*(iyEnd-iyStart+1)*(izEnd-izStart+1);
  printf("created header (%s) and binary (%s) files\n",
	 fNameHeader,fNameBinary);
  printf("file has %d floats and %lu Mbytes from (%d,%d,%d) to (%d,%d,%d)\n",
	 fsize,fsize*sizeof(float)/(1024*1024),ixStart,iyStart,izStart,ixEnd,iyEnd,izEnd);
}


// DumpSlicePtr: prints the components of an SlicePtr variable


void DumpSlicePtr(SlicePtr p){
  printf("File %s contains time evolution of (%d:%d,%d:%d,%d:%d)\n",
	 p->fNameHeader,
	 p->ixStart, p->ixEnd, 
	 p->iyStart, p->iyEnd, 
	 p->izStart, p->izEnd);
}


// OpenSliceFile: open file in RFS format that will be continuously appended


SlicePtr OpenSliceFile(int ixStart, int ixEnd,
		       int iyStart, int iyEnd,
		       int izStart, int izEnd,
		       float dx, float dy, float dz, float dt,
		       char *fName) {
//PPL  char procName[128]="**(OpenSliceFile)**";
  SlicePtr ret;
  ret = (SlicePtr) malloc(sizeof(Slice));

  // verify slice direction

  if (ixStart==ixEnd)
    ret->direction=XSLICE;
  else if (iyStart==iyEnd)
    ret->direction=YSLICE;
  else if (izStart==izEnd)
    ret->direction=ZSLICE;
  else {
    ret->direction=FULL;
  }

  // header and binary file names
  
  strcpy(ret->fName,fName);
  strcpy(ret->fNameHeader,fName);
  strcat(ret->fNameHeader,".rsf");

  //strcpy(ret->fNameBinary,FNAMEBINARYPATH);
  strcpy(ret->fNameBinary,ret->fNameHeader);
  strcat(ret->fNameBinary,"@");

  // create header and binary files in rsf format

  ret->fpHead=fopen(ret->fNameHeader, "w+");
  int direct=0;
  int err=open_direct_file(ret->fNameBinary, &ret->fdBinary, &direct);
  if (err != 0)
    io_fail("open", ret, err);
  if (!direct) {
    printf("[warning-msg] The file system of %s does not support O_DIRECT, writing through the page cache.\n", ret->fNameBinary);
    ret->alignment=1;
  }
  else if (direct_io_alignment(ret->fdBinary, &ret->alignment) != 0) {
    printf("[warning-msg] Could not get the O_DIRECT alignment of %s, using %d.\n", ret->fNameBinary, FALLBACK_DIRECT_IO_ALIGNMENT);
    ret->alignment=FALLBACK_DIRECT_IO_ALIGNMENT;
  }
  ret->offset=0;
  ret->bytes=0;
  ret->bufferFill=0;

  // the buffer holds a frame, up to MAX_DIRECT_IO_WRITE
  size_t frameBytes=(size_t)(ixEnd-ixStart+1)*(iyEnd-iyStart+1)*(izEnd-izStart+1)*sizeof(float);
  if (frameBytes > MAX_DIRECT_IO_WRITE)
    frameBytes=MAX_DIRECT_IO_WRITE;
  ret->bufferSize=ROUND_UP(frameBytes, ret->alignment);
  // posix_memalign needs at least the alignment of a pointer
  const size_t memoryAlignment=ret->alignment > sizeof(void*) ? ret->alignment : sizeof(void*);
  if ((err=posix_memalign(&ret->buffer, memoryAlignment, ret->bufferSize)) != 0)
    io_fail("allocate the buffer of", ret, err);

  ret->ixStart=ixStart;
  ret->ixEnd=ixEnd;
  ret->iyStart=iyStart;
  ret->iyEnd=iyEnd;
  ret->izStart=izStart;
  ret->izEnd=izEnd;
  ret->itCnt=0;
  ret->dx=dx;
  ret->dy=dy;
  ret->dz=dz;
  ret->dt=dt;

  char sName[16];
  switch(ret->direction) {
  case XSLICE:
    strcpy(sName,"XSlice");
    break;
  case YSLICE:
    strcpy(sName,"YSlice");
    break;
  case ZSLICE:
    strcpy(sName,"ZSlice");
    break;
  case FULL:
    strcpy(sName,"Grid Section");
    break;
  }
  return(ret);
}


// DumpSliceFile: appends one array to an opened RFS file 


void DumpSliceFile(int sx, int sy, int sz,
		   float *arrP, SlicePtr p) {

//PPL  int ix, iy, iz;
  int iy, iz;
  
  // dump section to binary file
  
  for (iz=p->izStart; iz<=p->izEnd; iz++)
    for (iy=p->iyStart; iy<=p->iyEnd; iy++)
      AppendSliceBytes(p,
	     (void *) (arrP+ind(p->ixStart,iy,iz)),
	     (p->ixEnd-p->ixStart+1)*sizeof(float));
  EndSliceFrame(p);

  // increase it count
  
  p->itCnt++;
}

void DumpSliceFile_Nofor(int sx, int sy, int sz,
		   float *arrP, SlicePtr p) {

//PPL  int ix, iy, iz;
  int iy, iz;
  size_t totalSize = (size_t)sx * sy * sz;

  // dump section to binary file

  AppendSliceBytes(p,
    (void *) arrP,
    totalSize*sizeof(float));
  EndSliceFrame(p);

  // increase it count

  p->itCnt++;
}


// SyncSliceFile: writes the bytes still in the buffer and fsyncs the binary file


void SyncSliceFile(SlicePtr p){

  // the rest of the last frame is written padded to the alignment, and the padding is truncated.
  // the offset does not move, so more frames may still be appended after a sync

  if (p->bufferFill > 0) {
    const size_t padded=ROUND_UP(p->bufferFill, p->alignment);
    memset((char*) p->buffer + p->bufferFill, 0, padded - p->bufferFill);
    pwrite_all(p, p->buffer, padded, p->offset);
  }
  if (ftruncate(p->fdBinary, p->bytes) != 0)
    io_fail("truncate", p, errno);
  if (fsync(p->fdBinary) != 0)
    io_fail("sync", p, errno);
}


// CloseSliceFile: close file in RFS format that has been continuously appended


void CloseSliceFile(SlicePtr p){

  fprintf(p->fpHead,"in=\"%s\"\n", p->fNameBinary);
  fprintf(p->fpHead,"data_format=\"native_float\"\n");
  fprintf(p->fpHead,"esize=%lu\n", sizeof(float)); 
  switch(p->direction) {
  case XSLICE:
    fprintf(p->fpHead,"n1=%d\n",p->iyEnd-p->iyStart+1);
    fprintf(p->fpHead,"n2=%d\n",p->izEnd-p->izStart+1);
    fprintf(p->fpHead,"n3=%d\n",p->itCnt);
    fprintf(p->fpHead,"d1=%f\n",p->dy);
    fprintf(p->fpHead,"d2=%f\n",p->dz);
    fprintf(p->fpHead,"d3=%f\n",p->dt);
    break;
  case YSLICE:
    fprintf(p->fpHead,"n1=%d\n",p->ixEnd-p->ixStart+1);
    fprintf(p->fpHead,"n2=%d\n",p->izEnd-p->izStart+1);
    fprintf(p->fpHead,"n3=%d\n",p->itCnt);
    fprintf(p->fpHead,"d1=%f\n",p->dx);
    fprintf(p->fpHead,"d2=%f\n",p->dz);
    fprintf(p->fpHead,"d3=%f\n",p->dt);
    break;
  case ZSLICE:
    fprintf(p->fpHead,"n1=%d\n",p->ixEnd-p->ixStart+1);
    fprintf(p->fpHead,"n2=%d\n",p->iyEnd-p->iyStart+1);
    fprintf(p->fpHead,"n3=%d\n",p->itCnt);
    fprintf(p->fpHead,"d1=%f\n",p->dx);
    fprintf(p->fpHead,"d2=%f\n",p->dy);
    fprintf(p->fpHead,"d3=%f\n",p->dt);
    break;
  case FULL:
    fprintf(p->fpHead,"n1=%d\n",p->ixEnd-p->ixStart+1);
    fprintf(p->fpHead,"n2=%d\n",p->iyEnd-p->iyStart+1);
    fprintf(p->fpHead,"n3=%d\n",p->izEnd-p->izStart+1);
    fprintf(p->fpHead,"n4=%d\n",p->itCnt);
    fprintf(p->fpHead,"d1=%f\n",p->dx);
    fprintf(p->fpHead,"d2=%f\n",p->dy);
    fprintf(p->fpHead,"d3=%f\n",p->dz);
    fprintf(p->fpHead,"d4=%f\n",p->dt);
    break;
  }
  fclose(p->fpHead);
  if (close(p->fdBinary) != 0)
    io_fail("close", p, errno);
  free(p->buffer);
}


// DumpSliceSummary: prints info of one array 


void   DumpSliceSummary(int sx, int sy, int sz,
			SlicePtr p,
			float dt, int it, float *arrP, float src) {

  int ix, iy, iz;
  float maxP, minP, valP;
  maxP=minP=arrP[ind(p->ixStart,p->iyStart,p->izStart)];
  for (iz=p->izStart; iz<=p->izEnd; iz++)
    for (iy=p->iyStart; iy<=p->iyEnd; iy++) 
      for (ix=p->ixStart; ix<=p->ixEnd; ix++) {
	valP=arrP[ind(ix,iy,iz)];
	maxP=fmaxf(maxP,valP);
	minP=fminf(minP,valP);
      }
  printf("Slice of %s at iteration; %5.5d; time(s); %f; max; %9.2e; min; %9.2e; src; %9.2e;\n",
	 p->fNameHeader, it, dt*(float)it, maxP, minP, src);
}


// SwapArrays: swap array pointers on time forward array propagation


void SwapArrays(float * restrict *pp, float * restrict *pc, float * restrict *qp, float * restrict *qc) {
  float *tmp;

  tmp=*pp;
  *pp=*pc;
  *pc=tmp;

  tmp=*qp;
  *qp=*qc;
  *qc=tmp;
}
