// Included only in the full private driver. The caller drops controller_owner
// before allocating a thread. The radio claim in cycle() serializes returns.
extern void t733_wlan_run(void);
bool t733_wlan_runtime_open(void)
{
    return !panicking && !get_system_inshutdown();
}
static void wlan_worker(void *arg __unused, wait_result_t result __unused)
{
    if (t733_wlan_runtime_open())
        t733_wlan_run();
    thread_terminate(current_thread());
}
static bool wlan_opt_in(void)
{
    unsigned enabled = 0, probe = 0;
    return return_enabled && wlan_stream_ready && t733_wlan_runtime_open() &&
        PE_parse_boot_argn("t733-wlan", &enabled, sizeof(enabled)) && enabled == 1 &&
        !PE_parse_boot_argn("t733-wpss-probe", &probe, sizeof(probe));
}
static void wlan_dispatch(void)
{
    if (return_pending || return_used || !t733_wlan_runtime_open())
        return;
    thread_t worker;
    if (kernel_thread_start(wlan_worker, NULL, &worker) == KERN_SUCCESS)
        thread_deallocate(worker);
    else
        printf("T733 WLAN worker unavailable\n");
}
