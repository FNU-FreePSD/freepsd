#ifndef PRONINX_DISK_LATENCY_H
#define PRONINX_DISK_LATENCY_H

#include "inc/types.h"

enum disk_operation {
  DISK_READ,
  DISK_WRITE,
  DISK_FSYNC,
  DISK_SLOT,
  DISK_COMMAND,
  DISK_OPERATIONS
};

struct disk_latency;
struct disk_sample {
  struct disk_latency *disk;
  int64_t start;
};

void disk_latency_attach(uint device, const char *name);
void disk_latency_detach(uint device);
struct disk_sample disk_latency_begin(uint device);
void disk_latency_end(struct disk_sample sample, enum disk_operation op, int failed);

#endif
