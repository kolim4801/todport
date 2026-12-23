/* SPDX-License-Identifier: GPL-3.0-or-later */
/* vim1s-bench — L0-9 VIM1S budget baseline harness (MASTER-PLAN §7).
 * Fork/exec a target and time the full launch (fork→reap, CLOCK_MONOTONIC).
 * Peak RSS is the maximum of two kernel mechanisms, each covering the other's
 * blind spot on this board kernel (7.0.0):
 *   vmhwm_kib  — /proc/<pid>/status VmHWM sampled at 200 µs, gated on exec
 *                detection (/proc/<pid>/exe differs from ours) so the fork
 *                copy of this tool never pollutes the peak. Catches early
 *                dynamic-loader growth, misses a spike after the last sample.
 *   rusage_kib — wait4() ru_maxrss of the reaped child (KiB): kernel-tracked,
 *                no sampling gap, catches the final spike — but the child's
 *                signal->maxrss is not synced continuously with the mm
 *                hiwater, so it can sit slightly *below* a mid-run VmHWM.
 *   rss_peak_kib = max(vmhwm_kib, rusage_kib) — a conservative upper bound
 *   of the true peak, exact to within the better of the two mechanisms.
 * harness_rss_kib (our own VmRSS before fork) bounds the pre-exec inflation
 * inherent in rusage_kib. The tool is dependency-free (musl, static) so it
 * measures the target, not the harness.
 *
 * usage: vim1s-bench LABEL -- CMD [ARGS...]
 * output: BENCH label=<L> wall_ms=<%.3f> rss_peak_kib=<n>
 *                       vmhwm_kib=<n|-> rusage_kib=<n> harness_rss_kib=<n>
 *                       rc=<n> */
#define _GNU_SOURCE /* wait4, clock_gettime, readlink */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define POLL_NS 200000L /* 200 µs: sub-ms exit detection so the wall of very
                         * short launches stays close to the blocking-wait4
                         * truth; longer runs are immune to the cadence */

static double now_ms(void)
{
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

/* RSS value in KiB for "VmRSS"/"VmHWM" from /proc/<pid>/status, or -1 if the
 * line is missing (pre-exec, zombie, gone). */
static long status_rss_kib(pid_t pid, const char *which)
{
  char path[64], buf[4096], needle[16];
  FILE *f;
  size_t n;
  char *line;
  long val;

  snprintf(path, sizeof(path), "/proc/%ld/status", (long)pid);
  f = fopen(path, "r");
  if (!f)
    return -1;
  n = fread(buf, 1, sizeof(buf) - 1, f);
  fclose(f);
  buf[n] = '\0';
  snprintf(needle, sizeof(needle), "%s:", which);
  line = strstr(buf, needle);
  if (!line)
    return -1;
  val = strtol(line + strlen(needle), NULL, 10);
  return val > 0 ? val : -1;
}

/* 0 while pid still runs our own image (pre-exec), 1 once the target image
 * is active, -1 if /proc/<pid>/exe is unreadable (zombie/reaped). */
static int exec_observed(pid_t pid, const char *self_exe)
{
  char path[64], exe[512];
  ssize_t len;

  snprintf(path, sizeof(path), "/proc/%ld/exe", (long)pid);
  len = readlink(path, exe, sizeof(exe) - 1);
  if (len < 0)
    return -1;
  exe[len] = '\0';
  return strcmp(exe, self_exe) == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
  char self_exe[512];
  ssize_t self_len;
  pid_t pid;
  int status = 0, exec_seen = 0, reaped = 0;
  long vmhwm = -1, sample, rusage_kib = -1, peak, harness_rss;
  double t0, t1;
  struct rusage ru;
  struct timespec nap = { 0, POLL_NS };

  if (argc < 4 || strcmp(argv[2], "--") != 0) {
    fprintf(stderr,
            "usage: %s LABEL -- CMD [ARGS...]\n", argv[0]);
    return 2;
  }

  self_len = readlink("/proc/self/exe", self_exe, sizeof(self_exe) - 1);
  if (self_len < 0) {
    perror("readlink /proc/self/exe");
    return 2;
  }
  self_exe[self_len] = '\0';
  harness_rss = status_rss_kib(getpid(), "VmRSS");

  /* an inherited SIGCHLD=SIG_IGN survives exec into this tool, auto-reaps
   * the child (every wait4 below → ECHILD) and would spin the poll loop
   * forever — restore the default disposition before forking */
  signal(SIGCHLD, SIG_DFL);

  fflush(NULL);
  t0 = now_ms();
  pid = fork();
  if (pid < 0) {
    perror("fork");
    return 2;
  }
  if (pid == 0) {
    execvp(argv[3], &argv[3]);
    fprintf(stderr, "vim1s-bench: exec %s: %s\n", argv[3], strerror(errno));
    _exit(127);
  }

  memset(&ru, 0, sizeof(ru));
  for (;;) {
    if (!exec_seen) {
      int ex = exec_observed(pid, self_exe);
      if (ex == 1)
        exec_seen = 1;
      /* ex < 0 (gone before exec seen): keep any sample, rusage still
       * covers the run */
    }
    if (exec_seen) {
      sample = status_rss_kib(pid, "VmHWM");
      if (sample > vmhwm)
        vmhwm = sample;
    }
    pid_t w = wait4(pid, &status, WNOHANG, &ru);
    if (w == pid) {
      reaped = 1;
      break; /* ru carries the child's kernel maxrss */
    }
    if (w < 0 && errno != EINTR) {
      perror("wait4"); /* cannot observe the exit — bail out, never spin */
      break;
    }
    nanosleep(&nap, NULL);
  }
  rusage_kib = ru.ru_maxrss > 0 ? ru.ru_maxrss : -1;
  t1 = now_ms();

  peak = vmhwm > rusage_kib ? vmhwm : rusage_kib;
  printf("BENCH label=%s wall_ms=%.3f rss_peak_kib=%ld vmhwm_kib=%ld"
         " rusage_kib=%ld harness_rss_kib=%ld rc=%d\n",
         argv[1], t1 - t0, peak, vmhwm, rusage_kib, harness_rss,
         reaped ? (WIFEXITED(status) ? WEXITSTATUS(status)
                                     : 128 + WTERMSIG(status))
                : -1);
  return 0;
}
