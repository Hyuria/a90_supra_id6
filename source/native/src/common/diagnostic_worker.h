#ifndef DIAGNOSTIC_WORKER_H
#define DIAGNOSTIC_WORKER_H

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <string.h>
#include <unistd.h>

/* The worker's stderr went to /dev/null, so no run of it under the HMI was ever readable and
   every failure to start looked identical to a failure to read. It now goes to a file in RAM --
   nothing is written to flash and it is cleared by a restart -- and falls back to /dev/null when
   that path is not writable, which is the case on the host test build. */
#ifndef DIAGNOSTIC_LOG_PATH
#define DIAGNOSTIC_LOG_PATH "/fs/ram5/boostdeck-collector.log"
#endif
/* A second worker that runs alongside the collector needs its own file: every launch opens
   its log with O_TRUNC, so sharing DIAGNOSTIC_LOG_PATH would wipe the collector's log. */
#ifndef TYRE_LOG_PATH
#define TYRE_LOG_PATH "/fs/ram5/boostdeck-tyres.log"
#endif

static inline pid_t launch_logged(const char *const *args,int output,const char *log_path) {
    pid_t child=-1;
    // /opt/sys/lib holds the DSI libraries the workers' MOST fallback opens.
    char library_path[] = "LD_LIBRARY_PATH=/lib:/usr/lib:/boot/lib:/opt/sys/lib";
    char *environment[] = {library_path, 0};
    int error;
#ifdef __QNX__
    // Explicitly pass only stdin, stdout and stderr to the diagnostic process.
    int null = open("/dev/null", O_RDWR);
    error = null < 0 ? errno : 0;
    if (!error) {
        int log = open(log_path, O_WRONLY|O_CREAT|O_TRUNC, 0644);
        int descriptors[] = {null, output < 0 ? null : output, log < 0 ? null : log};
        struct inheritance flags;
        memset(&flags, 0, sizeof flags);
        flags.flags = SPAWN_SETSIGDEF | SPAWN_SETSIGMASK;
        sigfillset(&flags.sigdefault);
        sigemptyset(&flags.sigmask);
        child = spawn(args[0], 3, descriptors, &flags,
                           const_cast<char *const *>(args), environment);
        if (child < 0) error = errno;
        if (log >= 0) close(log);
        close(null);
    }
#else
    posix_spawn_file_actions_t actions;
    error = posix_spawn_file_actions_init(&actions);
    if (!error) {
        error = posix_spawn_file_actions_addopen(&actions, 0, "/dev/null", O_RDONLY, 0);
        if (!error) {
            if (output < 0) error=posix_spawn_file_actions_addopen(&actions,1,"/dev/null",O_WRONLY,0);
            else error=posix_spawn_file_actions_adddup2(&actions,output,1);
        }
        if (!error) error = posix_spawn_file_actions_addopen(&actions,2,log_path,
                                                            O_WRONLY|O_CREAT|O_TRUNC,0644);
        if (error == ENOENT || error == EACCES || error == EROFS) /* host build: no /fs/ram5 */
            error = posix_spawn_file_actions_addopen(&actions,2,"/dev/null",O_WRONLY,0);
        if (!error)
            error = posix_spawn(&child, args[0], &actions, 0,
                                const_cast<char *const *>(args), environment);
        posix_spawn_file_actions_destroy(&actions);
    }
#endif
    return error ? -1 : child;
}

static inline pid_t launch(const char *const *args,int output) {
    return launch_logged(args,output,DIAGNOSTIC_LOG_PATH);
}

#endif
