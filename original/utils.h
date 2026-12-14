#ifndef _UTILS
#define _UTILS

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <math.h>
#include <string.h>
#include "map.h"


// DumpFieldToFile: dumps array into a file using RFS format


void   DumpFieldToFile(int sx, int sy, int sz,
		       int ixStart, int ixEnd,
		       int iyStart, int iyEnd,
		       int izStart, int izEnd,
		       float d1, float d2, float d3,
		       float *arrP, char *fName);


// SlicePtr: contains all info to progressely dump an array that changes over time into an RFS file


#define FNAMEBINARYPATH "./"


enum sliceDirection {XSLICE, YSLICE, ZSLICE, FULL};


typedef struct tsection {
  enum sliceDirection direction;
  int ixStart;
  int ixEnd;
  int iyStart;
  int iyEnd;
  int izStart;
  int izEnd;
  int itCnt;
  float dx;
  float dy;
  float dz;
  float dt;
  FILE *fpHead;
  // binary file, written with O_DIRECT: the data does not pass through the page cache
  int fdBinary;
  // alignment of the address, offset and size of a write, 1 if the file is not written with O_DIRECT
  size_t alignment;
  // bytes already written to the file (always aligned), where the next write goes
  size_t offset;
  // bytes appended to the file, without the padding of the last write
  size_t bytes;
  // O_DIRECT needs aligned writes, the arrays are copied to this aligned buffer before written.
  // the bytes of a frame that do not complete an aligned write stay in it, for the next frame
  void *buffer;
  size_t bufferSize;
  size_t bufferFill;
  char fName[128];
  char fNameHeader[128];
  char fNameBinary[128];
} Slice, *SlicePtr;


// DumpSlicePtr: prints the components of an SlicePtr variable


void DumpSlicePtr(SlicePtr p);


// OpenSliceFile: open file in RFS format that will be continuously appended


SlicePtr OpenSliceFile(int ixStart, int ixEnd,
		       int iyStart, int iyEnd,
		       int izStart, int izEnd,
		       float dx, float dy, float dz, float dt,
		       char *fName);


// DumpSliceFile: appends one array to an opened RFS file 


void DumpSliceFile(int sx, int sy, int sz,
		   float *arrP, SlicePtr p);

void DumpSliceFile_Nofor(int sx, int sy, int sz,
		   float *arrP, SlicePtr p);


// SyncSliceFile: writes the bytes still in the buffer and fsyncs the binary file,
// so everything appended so far is on the storage when it returns


void SyncSliceFile(SlicePtr p);


// CloseSliceFile: close file in RFS format that has been continuously appended


void CloseSliceFile(SlicePtr p);


// DumpSliceSummary: prints info of one array 


void DumpSliceSummary(int sx, int sy, int sz,
		      SlicePtr p,
		      float dt, int it, float *arrP, float src);


void SwapArrays(float * restrict *pp, float * restrict *pc, float * restrict *qp, float * restrict *qc);
#endif

