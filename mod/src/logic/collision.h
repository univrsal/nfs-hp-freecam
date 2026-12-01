#pragma once
#include <math.h>
#include <windows.h>

typedef struct Tri { float a[3], b[3], c[3]; float n[3]; DWORD tag; } Tri;

void coll_refresh(int force);           // rescan loaded collision lists (throttled unless force)
int  coll_num_lists(void);
int  coll_gather(const float mn[3], const float mx[3], Tri *out, int max);
void closest_point_on_tri(const float *p, const Tri *t, float *out);
int  vray_tri(float px, float pz, float ylo, float yhi, const Tri *t, float *yhit);
