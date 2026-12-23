#pragma once
#ifdef __cplusplus
extern "C" {
#endif
int t733_registry_address(unsigned char *out);
int t733_registry_identity(const unsigned char *mac);
// Match once synchronously before BSD attachment. The lifecycle worker
// must call stop on every exit, including partial registration failures.
int t733_registry_start(const unsigned char *mac);
// Follow-up match on the same IOService after ifnet_attach.
void t733_registry_publish(void);
unsigned t733_registry_publication_started(void);
int t733_registry_stop(void);
struct t733_registry_stats {
    unsigned stack,queries,interfaces,controllers,manager;
    unsigned config_roles,manager_roles;
};
struct t733_registry_stats t733_registry_status(void);
#ifdef __cplusplus
}
#endif
