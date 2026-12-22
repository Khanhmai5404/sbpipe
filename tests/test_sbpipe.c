// Bo test cho sbpipe. Dung: ./test_sbpipe [all|stress]
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DEV0 "/dev/sbpipe0"
#define DEV1 "/dev/sbpipe1"
#define REC 64
#define NWR 4
#define NRD 4
#define STRESS_SEC 65
#define MAXSEQ (1u << 28)
#define BIG (1 << 20)

static int fails;

#define CHECK(c) do { if (!(c)) { \
	printf("  FAIL dong %d: %s (errno=%d)\n", __LINE__, #c, errno); \
	return 1; } } while (0)

static int xopen(const char *p, int flags)
{
	int fd = open(p, flags);

	if (fd < 0) {
		perror(p);
		exit(2);
	}
	return fd;
}

static void drain(const char *p)
{
	char b[512];
	int fd = xopen(p, O_RDONLY | O_NONBLOCK);

	while (read(fd, b, sizeof(b)) > 0)
		;
	close(fd);
}

static size_t fill(int wfd)
{
	char b[REC] = {0};
	size_t total = 0;
	ssize_t n;

	while ((n = write(wfd, b, sizeof(b))) > 0)
		total += n;
	while ((n = write(wfd, b, 1)) > 0)
		total += n;
	return total;
}

static int t_basic(void)
{
	char b[32] = {0};
	int w = xopen(DEV0, O_WRONLY), r = xopen(DEV0, O_RDONLY);

	CHECK(write(w, "xin chao", 8) == 8);
	CHECK(read(r, b, sizeof(b)) == 8);
	CHECK(!memcmp(b, "xin chao", 8));
	close(w);
	close(r);
	return 0;
}

static int t_partial(void)
{
	char b[REC * 4] = {0};
	int w = xopen(DEV0, O_WRONLY | O_NONBLOCK);
	int r = xopen(DEV0, O_RDONLY | O_NONBLOCK);
	size_t cap = fill(w);

	CHECK(read(r, b, 100) == 100);		/* dung so byte yeu cau */
	CHECK(write(w, b, sizeof(b)) == 100);	/* >64: ghi nhieu nhat co the */
	close(w);
	drain(DEV0);
	CHECK(cap > 0);
	close(r);
	return 0;
}

static int t_eof(void)
{
	char b[8];
	int w = xopen(DEV0, O_WRONLY), r = xopen(DEV0, O_RDONLY);

	CHECK(write(w, "ab", 2) == 2);
	close(w);
	CHECK(read(r, b, sizeof(b)) == 2);	/* con du lieu thi doc not */
	CHECK(read(r, b, sizeof(b)) == 0);	/* roi moi EOF */
	close(r);
	return 0;
}

static int t_nonblock(void)
{
	char b[8];
	int w = xopen(DEV0, O_WRONLY | O_NONBLOCK);
	int r = xopen(DEV0, O_RDONLY | O_NONBLOCK);

	CHECK(read(r, b, sizeof(b)) == -1 && errno == EAGAIN);
	CHECK(fill(w) > 0);
	CHECK(write(w, "x", 1) == -1 && errno == EAGAIN);
	close(w);
	close(r);
	return 0;
}

static void *late_write(void *arg)
{
	usleep(200000);
	if (write(*(int *)arg, "z", 1) != 1)
		perror("late_write");
	return NULL;
}

static void *late_read(void *arg)
{
	char b[REC];

	usleep(200000);
	if (read(*(int *)arg, b, sizeof(b)) != REC)
		perror("late_read");
	return NULL;
}

static int t_block(void)
{
	char b[REC] = {0};
	pthread_t t;
	int w = xopen(DEV0, O_WRONLY), r = xopen(DEV0, O_RDONLY);
	int nb = xopen(DEV0, O_WRONLY | O_NONBLOCK);

	pthread_create(&t, NULL, late_write, &w);
	CHECK(read(r, b, 1) == 1 && b[0] == 'z');	/* reader ngu roi thuc */
	pthread_join(t, NULL);

	fill(nb);
	pthread_create(&t, NULL, late_read, &r);
	CHECK(write(w, b, REC) == REC);			/* writer ngu roi thuc */
	pthread_join(t, NULL);
	close(nb);
	close(w);
	close(r);
	return 0;
}

static void noop(int s) { (void)s; }

static int t_signal(void)
{
	struct sigaction sa = { .sa_handler = noop }, old;
	char b;
	int w = xopen(DEV0, O_WRONLY), r = xopen(DEV0, O_RDONLY);

	sigaction(SIGALRM, &sa, &old);		/* khong SA_RESTART */
	ualarm(200000, 0);
	CHECK(read(r, &b, 1) == -1 && errno == EINTR);
	int nb = xopen(DEV0, O_WRONLY | O_NONBLOCK);

	fill(nb);
	ualarm(200000, 0);
	CHECK(write(w, "x", 1) == -1 && errno == EINTR);
	sigaction(SIGALRM, &old, NULL);
	close(nb);
	close(w);
	close(r);
	return 0;
}

static int t_lseek(void)
{
	int r = xopen(DEV0, O_RDONLY);

	CHECK(lseek(r, 0, SEEK_SET) == -1 && errno == ESPIPE);
	close(r);
	return 0;
}

static int revents(int fd, short ev)
{
	struct pollfd p = { .fd = fd, .events = ev };

	return poll(&p, 1, 0) < 0 ? -1 : p.revents;
}

static int t_poll(void)
{
	int w = xopen(DEV0, O_WRONLY | O_NONBLOCK);
	int r = xopen(DEV0, O_RDONLY | O_NONBLOCK);

	CHECK(!(revents(r, POLLIN) & POLLIN));
	CHECK(revents(w, POLLOUT) & POLLOUT);
	fill(w);
	CHECK(revents(r, POLLIN) & POLLIN);
	CHECK(!(revents(w, POLLOUT) & POLLOUT));
	close(w);
	drain(DEV0);
	CHECK(revents(r, POLLIN) & POLLHUP);
	close(r);
	return 0;
}

static int t_independent(void)
{
	char b[8];
	int w0 = xopen(DEV0, O_WRONLY), w1 = xopen(DEV1, O_WRONLY);
	int r1 = xopen(DEV1, O_RDONLY | O_NONBLOCK);

	CHECK(write(w0, "abc", 3) == 3);
	CHECK(read(r1, b, sizeof(b)) == -1 && errno == EAGAIN);
	close(w0);
	close(w1);
	close(r1);
	return 0;
}

static int t_efault(void)
{
	void *volatile bad = (void *)1;	/* dia chi khong hop le */
	char b[8];
	int w = xopen(DEV0, O_WRONLY), r = xopen(DEV0, O_RDONLY);

	CHECK(write(w, bad, 8) == -1 && errno == EFAULT);
	CHECK(write(w, "ok", 2) == 2);
	CHECK(read(r, bad, 8) == -1 && errno == EFAULT);
	CHECK(read(r, b, sizeof(b)) == 2 && !memcmp(b, "ok", 2));
	close(w);
	close(r);
	return 0;
}

static void *big_writer(void *arg)
{
	int fd = *(int *)arg;
	static unsigned char b[BIG];
	size_t off = 0;

	for (size_t i = 0; i < BIG; i++)
		b[i] = i % 251;
	while (off < BIG) {
		ssize_t n = write(fd, b + off, BIG - off);

		if (n <= 0)
			break;
		off += n;
	}
	close(fd);
	return NULL;
}

static int t_big(void)
{
	unsigned char b[1000];
	size_t off = 0;
	ssize_t n;
	pthread_t t;
	int w = xopen(DEV0, O_WRONLY), r = xopen(DEV0, O_RDONLY);

	pthread_create(&t, NULL, big_writer, &w);
	while ((n = read(r, b, sizeof(b))) > 0)
		for (ssize_t i = 0; i < n; i++, off++)
			CHECK(b[i] == off % 251);
	pthread_join(t, NULL);
	CHECK(off == BIG);
	close(r);
	return 0;
}

/* Ban ghi 64 byte: id writer, so thu tu, phan con lai tinh tu (id, seq) */
struct wr { int fd, id; uint32_t sent; };

static int stop;
static long bad, dup_cnt, received;
static uint8_t *seen[NWR];

static void make_rec(unsigned char *rec, int id, uint32_t seq)
{
	rec[0] = id;
	memcpy(rec + 1, &seq, sizeof(seq));
	for (int i = 5; i < REC; i++)
		rec[i] = (unsigned char)(seq + id * 61 + i);
}

static void *rec_writer(void *arg)
{
	struct wr *a = arg;
	unsigned char rec[REC];

	while (!__atomic_load_n(&stop, __ATOMIC_RELAXED) && a->sent < MAXSEQ) {
		make_rec(rec, a->id, a->sent);
		if (write(a->fd, rec, REC) != REC)
			break;
		a->sent++;
	}
	close(a->fd);
	return NULL;
}

static void *rec_reader(void *arg)
{
	int fd = *(int *)arg;
	unsigned char rec[REC], want[REC];
	uint32_t seq;
	ssize_t n;

	while ((n = read(fd, rec, REC)) > 0) {
		memcpy(&seq, rec + 1, sizeof(seq));
		if (n != REC || rec[0] >= NWR || seq >= MAXSEQ) {
			__atomic_add_fetch(&bad, 1, __ATOMIC_RELAXED);
			continue;
		}
		make_rec(want, rec[0], seq);
		if (memcmp(rec, want, REC)) {
			__atomic_add_fetch(&bad, 1, __ATOMIC_RELAXED);
			continue;
		}
		uint8_t bit = 1 << (seq % 8);

		if (__atomic_fetch_or(&seen[rec[0]][seq / 8], bit, __ATOMIC_RELAXED) & bit)
			__atomic_add_fetch(&dup_cnt, 1, __ATOMIC_RELAXED);
		else
			__atomic_add_fetch(&received, 1, __ATOMIC_RELAXED);
	}
	return NULL;
}

static int t_stress(void)
{
	pthread_t tw[NWR], tr[NRD];
	struct wr a[NWR];
	int rfd[NRD];
	long sent = 0;

	for (int i = 0; i < NWR; i++) {
		seen[i] = calloc(MAXSEQ / 8, 1);
		CHECK(seen[i]);
	}
	/* mo het writer truoc khi doc, de khong gap EOF som */
	for (int i = 0; i < NWR; i++)
		a[i] = (struct wr){ xopen(DEV0, O_WRONLY), i, 0 };
	for (int i = 0; i < NRD; i++) {
		rfd[i] = xopen(DEV0, O_RDONLY);
		pthread_create(&tr[i], NULL, rec_reader, &rfd[i]);
	}
	for (int i = 0; i < NWR; i++)
		pthread_create(&tw[i], NULL, rec_writer, &a[i]);

	sleep(STRESS_SEC);
	__atomic_store_n(&stop, 1, __ATOMIC_RELAXED);

	for (int i = 0; i < NWR; i++) {
		pthread_join(tw[i], NULL);
		sent += a[i].sent;
	}
	for (int i = 0; i < NRD; i++) {
		pthread_join(tr[i], NULL);
		close(rfd[i]);
	}
	printf("  %d giay: gui=%ld, nhan=%ld, hong=%ld, trung=%ld\n",
	       STRESS_SEC, sent, received, bad, dup_cnt);
	CHECK(sent > 0 && received == sent && bad == 0 && dup_cnt == 0);
	return 0;
}

static void timeout_handler(int s)
{
	static const char m[] = "  FAIL: qua thoi gian (treo)\n";

	(void)s;
	if (write(1, m, sizeof(m) - 1) < 0)
		_exit(1);
	_exit(1);
}

static void run(const char *name, int (*fn)(void), int limit)
{
	int ret;

	drain(DEV0);
	drain(DEV1);
	signal(SIGALRM, timeout_handler);
	alarm(limit);
	ret = fn();
	alarm(0);
	printf("%s %s\n", ret ? "FAIL" : "PASS", name);
	fails += ret;
}

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	if (argc < 2 || strcmp(argv[1], "stress")) {
		run("TC01 ghi/doc co ban", t_basic, 30);
		run("TC02 EOF khi het writer", t_eof, 30);
		run("TC03 O_NONBLOCK rong/day", t_nonblock, 30);
		run("TC04 blocking read/write", t_block, 30);
		run("TC05 ngat bang signal", t_signal, 30);
		run("TC06 lseek tra ESPIPE", t_lseek, 30);
		run("TC07 poll", t_poll, 30);
		run("TC08 hai thiet bi doc lap", t_independent, 30);
		run("TC09 EFAULT khong doi buffer", t_efault, 30);
		run("TC10 truyen 1 MiB", t_big, 30);
		run("TC17 doc/ghi mot phan", t_partial, 30);
	}
	run("TC11 stress 4 writer + 4 reader, 65 giay", t_stress, 120);
	printf("So test FAIL: %d\n", fails);
	return fails != 0;
}
