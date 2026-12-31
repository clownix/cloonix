/* dtach - Copyright (C) 2004-2016 Ned T. Crigler  SPDX-License-Identifier: GPL-2.0-or-later */
#include "dtach.h"

struct pty
{
	int fd;
	pid_t pid;
	struct winsize ws;
};

struct client
{
	struct client *next;
	struct client **pprev;
	int fd;
	int attached;
	/* bytes it could not take, told in its next write */
	unsigned long long lost;
};

static struct client *clients;
static struct pty the_pty;

/* the last bytes of the console, in <sockname>.tail at most every second */
#define TAIL_LEN 2048
static unsigned char tail[TAIL_LEN];
static size_t tail_end, tail_len;
static int tail_dirty;
static time_t tail_said;

static void
unlink_socket(void)
{
	unlink(sockname);
}

static void
die(int sig)
{
	if (sig == SIGCHLD)
		return;
	exit(1);
}

static int
setnonblocking(int fd)
{
	int flags;

#if defined(O_NONBLOCK)
	flags = fcntl(fd, F_GETFL);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0)
		return -1;
	return 0;
#elif defined(FIONBIO)
	flags = 1;
	if (ioctl(fd, FIONBIO, &flags) < 0)
		return -1;
	return 0;
#else
#warning Do not know how to set non-blocking mode.
	return 0;
#endif
}

static int
init_pty(char **argv, int statusfd)
{
	/* the original terminal settings; the attacher sends the window size */
	memset(&the_pty.ws, 0, sizeof(struct winsize));

	if (!dont_have_tty)
		the_pty.pid = forkpty(&the_pty.fd, NULL, &orig_term, NULL);
	else
		the_pty.pid = forkpty(&the_pty.fd, NULL, NULL, NULL);
	if (the_pty.pid < 0)
		return -1;
	else if (the_pty.pid == 0)
	{
		execvp(*argv, argv);

		/* the error to statusfd, else stdout */
		if (statusfd != -1)
			dup2(statusfd, 1);
		else
			printf(EOS "\r\n");

		printf("%s: could not execute %s: %s\r\n", progname,
		       *argv, strerror(errno));
		fflush(stdout);
		_exit(127);
	}
	return 0;
}

/* The name may still be held by a master that ends: 2 s for it. One killed
   left it, and nobody listens there. */
static int
bind_name(int s, struct sockaddr_un *name)
{
	int i, c;

	for (i = 0; i < 100; i++)
	{
		if (!bind(s, (struct sockaddr*)name, sizeof(*name)))
			return 0;
		if (errno != EADDRINUSE)
			return -1;
		c = socket(PF_UNIX, SOCK_STREAM, 0);
		if (c >= 0)
		{
			if (connect(c, (struct sockaddr*)name, sizeof(*name)) &&
			    errno == ECONNREFUSED)
				unlink(name->sun_path);
			close(c);
		}
		usleep(20000);
	}
	errno = EADDRINUSE;
	return -1;
}

static int
create_socket(char *name)
{
	int s;
	struct sockaddr_un sockun;

	if (strlen(name) > sizeof(sockun.sun_path) - 1)
	{
		errno = ENAMETOOLONG;
		return -1;
	}

	s = socket(PF_UNIX, SOCK_STREAM, 0);
	if (s < 0)
		return -1;
	sockun.sun_family = AF_UNIX;
	strcpy(sockun.sun_path, name);
	if (bind_name(s, &sockun))
	{
		close(s);
		return -1;
	}
	if (listen(s, 128) < 0)
	{
		close(s);
		return -1;
	}
	if (setnonblocking(s) < 0)
	{
		close(s);
		return -1;
	}
	if (chmod(name, 0600) < 0)
	{
		close(s);
		return -1;
	}
	return s;
}

static void
update_socket_modes(int exec)
{
	struct stat st;
	mode_t newmode;

	if (stat(sockname, &st) < 0)
		return;

	if (exec)
		newmode = st.st_mode | S_IXUSR;
	else
		newmode = st.st_mode & ~S_IXUSR;

	if (st.st_mode != newmode)
		chmod(sockname, newmode);
}

static void
tail_add(unsigned char *buf, size_t len)
{
	size_t i;

	for (i = 0; i < len; i++)
	{
		tail[tail_end] = buf[i];
		tail_end = (tail_end + 1) % TAIL_LEN;
	}
	tail_len = (tail_len + len > TAIL_LEN) ? TAIL_LEN : tail_len + len;
	tail_dirty = 1;
}

/* rewritten whole, renamed into place: a reader never sees half of it */
static void
tail_write(void)
{
	char path[PATH_MAX], tmp[PATH_MAX];
	size_t start = (tail_end + TAIL_LEN - tail_len) % TAIL_LEN;
	size_t first = (start + tail_len > TAIL_LEN) ? TAIL_LEN - start : tail_len;
	int fd;

	tail_dirty = 0;
	tail_said = time(NULL);
	if ((snprintf(path, sizeof(path), "%s.tail", sockname) >= (int) sizeof(path)) ||
	    (snprintf(tmp, sizeof(tmp), "%s.tail.tmp", sockname) >= (int) sizeof(tmp)))
		return;
	fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0)
		return;
	if ((write(fd, tail + start, first) != (ssize_t) first) ||
	    (write(fd, tail, tail_len - first) != (ssize_t) (tail_len - first)))
	{
		close(fd);
		unlink(tmp);
		return;
	}
	close(fd);
	if (rename(tmp, path))
		unlink(tmp);
}

/* at exit: the last lines before the guest went, a panic among them */
static void
tail_flush(void)
{
	if (tail_dirty)
		tail_write();
}

/* What the client takes now, its loss told first: the pty is never left
   unread for a client that does not read, the guest never waits on it. */
static void
client_send(struct client *p, unsigned char *buf, ssize_t len)
{
	unsigned char out[BUFSIZE + 128];
	ssize_t n, done = 0, head = 0;

	if (p->lost)
		head = snprintf((char *) out, 128, "\r\n[dtach: %llu bytes of the "
		                "console lost, this console did not read them]\r\n",
		                p->lost);
	memcpy(out + head, buf, len);
	while (done < head + len)
	{
		n = write(p->fd, out + done, head + len - done);
		if (n > 0)
			done += n;
		else if (n < 0 && errno == EINTR)
			continue;
		else
			break;
	}
	if (done < head)
		p->lost += len;
	else
		p->lost = head + len - done;
}

/* What the pty does not take yet; the clients are not read meanwhile, it
   is: a program that waits for its output to be read would never read. */
static unsigned char late[BUFSIZE];
static ssize_t late_len, late_done;

static void
late_write(void)
{
	ssize_t n = write(the_pty.fd, late + late_done, late_len - late_done);

	if (n > 0)
		late_done += n;
	else if (n < 0 && errno != EAGAIN && errno != EINTR)
		late_done = late_len;
}

/* pty output to the attached clients; the pty gone, exit. */
static void
pty_activity(void)
{
	unsigned char buf[BUFSIZE];
	ssize_t len;
	struct client *p;

	len = read(the_pty.fd, buf, sizeof(buf));

	if (len < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	if (len <= 0)
		exit(1);
	tail_add(buf, len);
	for (p = clients; p; p = p->next)
		if (p->attached)
			client_send(p, buf, len);
}

static void
control_activity(int s)
{
	int fd;
	struct client *p;
 
	fd = accept(s, NULL, NULL);
	if (fd < 0)
		return;
	else if (fd >= FD_SETSIZE || setnonblocking(fd) < 0)
	{
		close(fd);
		return;
	}

	p = malloc(sizeof(struct client));
	if (!p)
	{
		close(fd);
		return;
	}
	p->fd = fd;
	p->attached = 0;
	p->lost = 0;
	p->pprev = &clients;
	p->next = *(p->pprev);
	if (p->next)
		p->next->pprev = &p->next;
	*(p->pprev) = p;
}

static void
client_activity(struct client *p)
{
	ssize_t len;
	struct packet pkt;

	memset(&pkt, 0, sizeof(struct packet));
	len = read(p->fd, &pkt, sizeof(struct packet));
	if (len < 0 && (errno == EAGAIN || errno == EINTR))
		return;

	if (len <= 0)
	{
		close(p->fd);
		if (p->next)
			p->next->pprev = p->pprev;
		*(p->pprev) = p->next;
		free(p);
		return;
	}

	/* A packet is fixed size: act only on a whole one, a partial read left len and the union uninitialised. */
	if (len != (ssize_t) sizeof(struct packet))
		return;

	if (pkt.type == MSG_PUSH)
	{
		if (pkt.len <= sizeof(pkt.u.buf))
		{
			memcpy(late, pkt.u.buf, pkt.len);
			late_len = pkt.len;
			late_done = 0;
			late_write();
		}
	}

	else if (pkt.type == MSG_ATTACH)
		p->attached = 1;

	/* Window size, at attach and on resize. */
	else if (pkt.type == MSG_WINCH)
	{
		the_pty.ws = pkt.u.ws;
		ioctl(the_pty.fd, TIOCSWINSZ, &the_pty.ws);
	}
}

/* The master: watches the pty process and the attached clients. */
static void
master_process(int s, char **argv, int statusfd)
{
	struct client *p, *next;
	fd_set readfds, writefds;
	int highest_fd;
	int nullfd;

	int has_attached_client = 0;

	setsid();

	atexit(unlink_socket);
	atexit(tail_flush);

	signal(SIGCHLD, die);
	if (init_pty(argv, statusfd) < 0)
	{
		if (statusfd != -1)
			dup2(statusfd, 1);
		if (errno == ENOENT)
			printf("%s: Could not find a pty.\n", progname);
		else
			printf("%s: init_pty: %s\n", progname, strerror(errno));
		exit(1);
	}

	setnonblocking(the_pty.fd);
	signal(SIGPIPE, SIG_IGN);
	signal(SIGXFSZ, SIG_IGN);
	signal(SIGHUP, SIG_IGN);
	signal(SIGTTIN, SIG_IGN);
	signal(SIGTTOU, SIG_IGN);
	signal(SIGINT, die);
	signal(SIGTERM, die);

	if (statusfd != -1)
		close(statusfd);

	/* daemon: stdin/stdout/stderr on /dev/null */
	nullfd = open("/dev/null", O_RDWR);
	dup2(nullfd, 0);
	dup2(nullfd, 1);
	dup2(nullfd, 2);
	if (nullfd > 2)
		close(nullfd);

	/* emptied: a tail of a guest gone before, of the same name, is not this one */
	tail_write();

	while (1)
	{
		int new_has_attached_client = 0;
		struct timeval tv = {1, 0};

		FD_ZERO(&readfds);
		FD_ZERO(&writefds);
		if (late_done < late_len)
			FD_SET(the_pty.fd, &writefds);
		FD_SET(s, &readfds);
		highest_fd = s;

		FD_SET(the_pty.fd, &readfds);
		if (the_pty.fd > highest_fd)
			highest_fd = the_pty.fd;

		for (p = clients; p; p = p->next)
		{
			if (late_done == late_len)
				FD_SET(p->fd, &readfds);
			if (p->fd > highest_fd)
				highest_fd = p->fd;

			if (p->attached)
				new_has_attached_client = 1;
		}

		if (has_attached_client != new_has_attached_client)
		{
			update_socket_modes(new_has_attached_client);
			has_attached_client = new_has_attached_client;
		}

		if (select(highest_fd + 1, &readfds, &writefds, NULL,
		           tail_dirty ? &tv : NULL) < 0)
		{
			if (errno == EINTR || errno == EAGAIN)
				continue;
			exit(1);
		}
		if (tail_dirty && (time(NULL) != tail_said))
			tail_write();

		if (FD_ISSET(s, &readfds))
			control_activity(s);
		if (FD_ISSET(the_pty.fd, &writefds))
			late_write();
		for (p = clients; p; p = next)
		{
			next = p->next;
			if (FD_ISSET(p->fd, &readfds) && late_done == late_len)
				client_activity(p);
		}
		if (FD_ISSET(the_pty.fd, &readfds))
			pty_activity();
	}
}

int
master_main(char **argv)
{
	int fd[2] = {-1, -1};
	int s;
	pid_t pid;

	s = create_socket(sockname);
	if (s < 0 && errno == ENAMETOOLONG)
	{
		char *slash = strrchr(sockname, '/');

		/* a long socket path shortened by chdir */
		if (slash)
		{
			int dirfd = open(".", O_RDONLY);

			if (dirfd >= 0)
			{
				*slash = '\0';
				if (chdir(sockname) >= 0)
				{
					s = create_socket(slash + 1);
					fchdir(dirfd);
				}
				*slash = '/';
				close(dirfd);
			}
		}
	}
	if (s < 0)
	{
		printf("%s: %s: %s\n", progname, sockname, strerror(errno));
		return 1;
	}

	fcntl(s, F_SETFD, FD_CLOEXEC);

	/* Closed by exec: the fork below reports an exec failure, cloonix reads the exit status. */
	if (pipe(fd) >= 0)
	{
		if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) < 0 ||
		    fcntl(fd[1], F_SETFD, FD_CLOEXEC) < 0)
		{
			close(fd[0]);
			close(fd[1]);
			fd[0] = fd[1] = -1;
		}
	}

	pid = fork();
	if (pid < 0)
	{
		printf("%s: fork: %s\n", progname, strerror(errno));
		unlink_socket();
		return 1;
	}
	else if (pid == 0)
	{
		if (fd[0] != -1)
			close(fd[0]);
		master_process(s, argv, fd[1]);
		return 0;
	}

	if (fd[0] != -1)
	{
		char buf[1024];
		ssize_t len;

		close(fd[1]);
		len = read(fd[0], buf, sizeof(buf));
		if (len > 0)
		{
			write(2, buf, len);
			kill(pid, SIGTERM);
			return 1;
		}
		close(fd[0]);
	}
	close(s);
	return 0;
}
