#ifndef G1_BUNDLE_H
#define G1_BUNDLE_H
#include <stdbool.h>
#include <stddef.h>
enum part { APP, APP_MAP, LOADER, LOADER_MAP, PROFILE, HOST, SETTINGS, PARTS };
struct bytes { const unsigned char *data; size_t size; };
struct bundle;
/* Reference buffers come from an independent review, never from staging.
 * Staging is a private flat directory. Consumers use the returned bytes. */
struct bundle *bundle_capture(const char *,const struct bytes approved[PARTS]);
struct bundle *bundle_capture_from(const char *,const char *,const char *,const struct bytes approved[PARTS]);
bool bundle_matches(const struct bundle *);
struct bytes bundle_get(const struct bundle *,enum part);
void bundle_free(struct bundle *);
extern const char *const part_names[PARTS];
#endif
