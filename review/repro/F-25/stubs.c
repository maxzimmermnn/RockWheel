#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
struct dim;
/* stubs */
int sim_open(const char *p, int f, ...) { return open(p, f); }
ssize_t sim_read(int fd, void *b, size_t n) { return read(fd, b, n); }
int sim_close(int fd) { return close(fd); }
off_t sim_lseek(int fd, off_t o, int w) { return lseek(fd, o, w); }
off_t sim_ffilesize(int fd) { struct stat st; fstat(fd, &st); return st.st_size; }
void yield(void) {}
void debugf(const char *fmt, ...) { (void)fmt; }
int base64_decode(void){ return 0; }
int get_ogg_format_and_move_to_comments(void){ return 0; }
int id3_unsynchronize(void){ return 0; }
int ogg_file_init(void){ return 0; }
int ogg_file_read(void){ return -1; }
void output_row_8_native(void){}
void recalc_dimension(void *dst, void *src) { (void)dst; (void)src; }

