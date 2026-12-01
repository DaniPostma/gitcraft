#include "core/process.hpp"

#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

namespace gitcraft {

namespace {

bool make_pipe_cloexec(int fds[2]) {
  if (::pipe(fds) != 0) return false;
  for (int i = 0; i < 2; ++i) {
    int flags = ::fcntl(fds[i], F_GETFD);
    if (flags >= 0) {
      ::fcntl(fds[i], F_SETFD, flags | FD_CLOEXEC);
    }
  }
  return true;
}

void set_nonblocking(int fd) {
  int flags = ::fcntl(fd, F_GETFL, 0);
  if (flags >= 0) {
    ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
  }
}

void close_if_open(int& fd) {
  if (fd >= 0) {
    ::close(fd);
    fd = -1;
  }
}

}  // namespace

ProcessResult run_process(const std::vector<std::string>& argv,
                          const ProcessOptions& opts) {
  ProcessResult res;
  if (argv.empty()) {
    res.stderr_str = "run_process: empty argv";
    return res;
  }

  static std::once_flag sigpipe_once;
  std::call_once(sigpipe_once, []() { std::signal(SIGPIPE, SIG_IGN); });

  int in_pipe[2] = {-1, -1};
  int out_pipe[2] = {-1, -1};
  int err_pipe[2] = {-1, -1};

  if (!make_pipe_cloexec(in_pipe) || !make_pipe_cloexec(out_pipe) ||
      !make_pipe_cloexec(err_pipe)) {
    res.stderr_str = std::string("pipe failed: ") + std::strerror(errno);
    close_if_open(in_pipe[0]);
    close_if_open(in_pipe[1]);
    close_if_open(out_pipe[0]);
    close_if_open(out_pipe[1]);
    close_if_open(err_pipe[0]);
    close_if_open(err_pipe[1]);
    return res;
  }

  // Prepare argv pointers before fork (no heap allocations in child).
  std::vector<char*> c_argv;
  c_argv.reserve(argv.size() + 1);
  for (const auto& s : argv) {
    c_argv.push_back(const_cast<char*>(s.c_str()));
  }
  c_argv.push_back(nullptr);

  pid_t pid = ::fork();
  if (pid < 0) {
    res.stderr_str = std::string("fork failed: ") + std::strerror(errno);
    close_if_open(in_pipe[0]);
    close_if_open(in_pipe[1]);
    close_if_open(out_pipe[0]);
    close_if_open(out_pipe[1]);
    close_if_open(err_pipe[0]);
    close_if_open(err_pipe[1]);
    return res;
  }

  if (pid == 0) {
    ::dup2(in_pipe[0], STDIN_FILENO);
    ::dup2(out_pipe[1], STDOUT_FILENO);
    ::dup2(err_pipe[1], STDERR_FILENO);

    ::close(in_pipe[0]);
    ::close(in_pipe[1]);
    ::close(out_pipe[0]);
    ::close(out_pipe[1]);
    ::close(err_pipe[0]);
    ::close(err_pipe[1]);

    if (!opts.cwd.empty()) {
      if (::chdir(opts.cwd.c_str()) != 0) {
        _exit(127);
      }
    }

    for (const auto& k : opts.unset_env) {
      ::unsetenv(k.c_str());
    }
    ::setenv("GIT_TERMINAL_PROMPT", "0", 1);
    if (!opts.inherit_locale) {
      ::setenv("LC_ALL", "C", 1);
    }
    for (const auto& [k, v] : opts.env) {
      ::setenv(k.c_str(), v.c_str(), 1);
    }

    ::execvp(c_argv[0], c_argv.data());
    _exit(127);
  }

  // Parent process
  close_if_open(in_pipe[0]);
  close_if_open(out_pipe[1]);
  close_if_open(err_pipe[1]);

  if (opts.stdin_data.empty()) {
    close_if_open(in_pipe[1]);
  } else {
    set_nonblocking(in_pipe[1]);
  }
  set_nonblocking(out_pipe[0]);
  set_nonblocking(err_pipe[0]);

  size_t stdin_offset = 0;
  char buf[16384];

  while (in_pipe[1] >= 0 || out_pipe[0] >= 0 || err_pipe[0] >= 0) {
    struct pollfd pfds[3];
    int nfds = 0;
    int idx_in = -1, idx_out = -1, idx_err = -1;

    if (in_pipe[1] >= 0) {
      idx_in = nfds;
      pfds[nfds++] = {in_pipe[1], POLLOUT, 0};
    }
    if (out_pipe[0] >= 0) {
      idx_out = nfds;
      pfds[nfds++] = {out_pipe[0], POLLIN, 0};
    }
    if (err_pipe[0] >= 0) {
      idx_err = nfds;
      pfds[nfds++] = {err_pipe[0], POLLIN, 0};
    }

    int pr = ::poll(pfds, static_cast<nfds_t>(nfds), -1);
    if (pr < 0) {
      if (errno == EINTR) continue;
      break;
    }

    if (idx_in >= 0) {
      short rev = pfds[idx_in].revents;
      if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
        close_if_open(in_pipe[1]);
      } else if (rev & POLLOUT) {
        size_t remaining = opts.stdin_data.size() - stdin_offset;
        if (remaining == 0) {
          close_if_open(in_pipe[1]);
        } else {
          ssize_t w = ::write(in_pipe[1], opts.stdin_data.data() + stdin_offset, remaining);
          if (w > 0) {
            stdin_offset += static_cast<size_t>(w);
            if (stdin_offset >= opts.stdin_data.size()) {
              close_if_open(in_pipe[1]);
            }
          } else if (w < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
            close_if_open(in_pipe[1]);
          }
        }
      }
    }

    if (idx_out >= 0) {
      short rev = pfds[idx_out].revents;
      if (rev & (POLLIN | POLLHUP)) {
        while (true) {
          ssize_t r = ::read(out_pipe[0], buf, sizeof(buf));
          if (r > 0) {
            res.stdout_str.append(buf, static_cast<size_t>(r));
          } else if (r == 0) {
            close_if_open(out_pipe[0]);
            break;
          } else {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            close_if_open(out_pipe[0]);
            break;
          }
        }
      } else if (rev & (POLLERR | POLLNVAL)) {
        close_if_open(out_pipe[0]);
      }
    }

    if (idx_err >= 0) {
      short rev = pfds[idx_err].revents;
      if (rev & (POLLIN | POLLHUP)) {
        while (true) {
          ssize_t r = ::read(err_pipe[0], buf, sizeof(buf));
          if (r > 0) {
            res.stderr_str.append(buf, static_cast<size_t>(r));
          } else if (r == 0) {
            close_if_open(err_pipe[0]);
            break;
          } else {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            close_if_open(err_pipe[0]);
            break;
          }
        }
      } else if (rev & (POLLERR | POLLNVAL)) {
        close_if_open(err_pipe[0]);
      }
    }
  }

  int status = 0;
  while (::waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) break;
  }
  if (WIFEXITED(status)) {
    res.exit_code = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    res.exit_code = 128 + WTERMSIG(status);
  } else {
    res.exit_code = -1;
  }
  return res;
}

}  // namespace gitcraft
