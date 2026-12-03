#ifndef TERMPROXY_PLATFORM_H
#define TERMPROXY_PLATFORM_H

#include "proxy.h"

enum { PATH_CAPACITY = 4096 };

typedef void (*ListenerVisitor)(uint16_t port, unsigned int family, const char *client, void *data);

const char *proxy_process_name(const char *path);
const char *program_basename(const char *path);
void visit_proxy_listeners(ListenerVisitor visit, void *data);
bool parent_shell(char out[PATH_CAPACITY]);
bool program_is(const char *path, const char *name);
bool shell_name_is_known(const char *path);

int launch_shell(const char *requested, const Profile *profile);
int launch_command(char **command, const Profile *profile);

#endif
