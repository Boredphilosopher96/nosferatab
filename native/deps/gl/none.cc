// Stands in for the object of build.sh on a system that lock.txt has none for yet. Pages get no WebGL context there.
extern "C" __attribute__((visibility("default"))) void (*nt_angle_find(const char *))() { return nullptr; }
