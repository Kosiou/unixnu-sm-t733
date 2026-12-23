"""Apply the private return channel to a supplied USB source without reading the key."""


def with_return(source):
    def replace(old, new):
        nonlocal source
        if source.count(old) != 1:
            raise ValueError('Unexpected NativeUsbDebug return insertion site')
        source = source.replace(old, new)

    replace('char command[64];','char command[96];')
    replace('static void command_line(void)', '#include "Return.h"\nstatic void command_line(void)')
    replace('    else if (!strcmp(u.command, "ping"))','    else if (!strncmp(u.command, "return ", 7))\n        return_command(u.command);\n    else if (!strcmp(u.command, "ping"))')
    replace('                u.command_overflow = true;\n        }','                u.command_overflow = true;\n        } else {\n            u.command_overflow = true;\n        }')
    replace('    unsigned reported_generation = 0;', '''    unsigned opt_in = 0;
    return_enabled = PE_parse_boot_argn("t733-usb-return", &opt_in, sizeof(opt_in)) && opt_in == 1;
    unsigned reported_generation = 0;''')
    replace('        if (!panicking && native_usb_net_set_link) {','''        if (return_pending && !panicking) {
            return_pending = false;
            thread_t worker;
            if (kernel_thread_start(return_worker, NULL, &worker) == KERN_SUCCESS)
                thread_deallocate(worker);
            else
                printf("T733 RETURN stopped worker\\n");
        }
        if (!panicking && native_usb_net_set_link) {''')
    return source


def cdc_source(repo, name):
    """Apply SM-T733 edits to the exact public base. See NativeUsbDebug/NOTICE."""
    import json
    from pathlib import Path
    import subprocess
    spec = json.loads(Path(__file__).with_name('cdc-edits.json').read_text())[name]
    path = 'drivers/NativeUsbDebug/' + name
    git = ['git', '-C', repo]
    if subprocess.check_output([*git, 'rev-parse', 'HEAD:' + path], text=True).strip() != spec['base']:
        raise ValueError('Review CDC edits against updated base')
    lines = subprocess.check_output([*git, 'show', 'HEAD:' + path], text=True).splitlines(True)
    for first, end, insertion in reversed(spec['edits']):
        lines[first:end] = insertion.splitlines(True)
    return ''.join(lines)
