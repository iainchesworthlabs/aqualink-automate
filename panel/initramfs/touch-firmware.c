/* Read the firmware of the touch chip from the Android boot image of the frame.
 *
 * usage: touch-firmware <boot partition or disk> <output file>
 *
 * The firmware belongs to the maker of the frame, so an image for other people cannot hold it. Each frame
 * has its own copy, in the Linux kernel of its Android. This program opens the storage only for reading.
 *
 * The firmware is a table of pairs (register, value), 32 bits each, little-endian. A pair with the register
 * 0xf0 selects a page. Nothing else in the kernel looks like this, so the table needs no known address.
 */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define BOARD "rockchip,rk3326-rf102g-lp3-v10"
#define PAGE_SELECT 0xf0
#define LAST_REGISTER 0xfc
#define MIN_PAIRS 1000
#define MAX_PAIRS 20000
#define MIN_PAGES 20
#define MAX_PART (64u << 20)
#define SEARCH_STEP (512u << 10)
#define SEARCH_END (1024ull << 20)

/* The start of the header of an Android boot image, version 0. */
struct header {
	char magic[8];
	uint32_t kernel_size, kernel_address, ramdisk_size, ramdisk_address;
	uint32_t second_size, second_address, tags_address, page_size;
};

static int read_all(int file, void *data, size_t size, off_t offset)
{
	while (size > 0) {
		ssize_t count = pread(file, data, size, offset);

		if (count <= 0)
			return -1;
		data = (char *)data + count;
		size -= count;
		offset += count;
	}
	return 0;
}

static unsigned char *read_part(int file, uint32_t size, off_t offset)
{
	unsigned char *data = size && size <= MAX_PART ? malloc(size) : NULL;

	if (data && read_all(file, data, size, offset)) {
		free(data);
		data = NULL;
	}
	return data;
}

/* Find the boot image. In the boot partition it is at the start. */
static off_t find_image(int file, struct header *header)
{
	for (off_t offset = 0; offset < (off_t)SEARCH_END; offset += SEARCH_STEP) {
		if (read_all(file, header, sizeof(*header), offset))
			break;
		if (!memcmp(header->magic, "ANDROID!", 8) && header->page_size >= 2048 &&
		    header->page_size <= 16384 && !(header->page_size & (header->page_size - 1)))
			return offset;
	}
	return -1;
}

static uint32_t word(const unsigned char *data)
{
	return data[0] | data[1] << 8 | data[2] << 16 | (uint32_t)data[3] << 24;
}

/* Find each table in the kernel. Return the number of tables, and the place of the last one. */
static int find_tables(const unsigned char *kernel, uint32_t size, size_t *start, size_t *length)
{
	int tables = 0;

	for (size_t phase = 0; phase < 8; phase += 4) {
		size_t first = 0, pairs = 0, pages = 0;

		for (size_t at = phase; ; at += 8) {
			uint32_t name = at + 8 <= size ? word(kernel + at) : UINT32_MAX;

			if (name <= LAST_REGISTER && name % 4 == 0) {
				/* The table starts with a page select. */
				if (!pairs && name != PAGE_SELECT)
					continue;
				if (!pairs++)
					first = at;
				pages += name == PAGE_SELECT;
				continue;
			}
			if (pairs >= MIN_PAIRS && pairs <= MAX_PAIRS && pages >= MIN_PAGES) {
				*start = first;
				*length = pairs * 8;
				tables++;
			}
			if (at + 8 > size)
				break;
			pairs = pages = 0;
		}
	}
	return tables;
}

static int fail(const char *text)
{
	fprintf(stderr, "touch-firmware: %s\n", text);
	return 1;
}

int main(int argc, char **argv)
{
	struct header header;
	size_t start = 0, length = 0;

	if (argc != 3)
		return fail("usage: touch-firmware <boot partition or disk> <output file>");

	int storage = open(argv[1], O_RDONLY | O_CLOEXEC);

	if (storage < 0)
		return fail("cannot open the storage");

	off_t image = find_image(storage, &header);

	if (image < 0)
		return fail("there is no Android boot image");

	off_t page = header.page_size;
	off_t second_at = image + page * (1 + ((off_t)header.kernel_size + page - 1) / page +
					  ((off_t)header.ramdisk_size + page - 1) / page);
	unsigned char *kernel = read_part(storage, header.kernel_size, image + page);
	unsigned char *second = read_part(storage, header.second_size, second_at);

	close(storage);
	if (!kernel || !second)
		return fail("cannot read the boot image");
	if (!memmem(second, header.second_size, BOARD, sizeof(BOARD) - 1))
		return fail("the Android on this frame is for a different board");
	if (header.kernel_size < 64 || memcmp(kernel + 56, "ARMd", 4))
		return fail("the Android kernel is compressed or is not for this processor");

	int tables = find_tables(kernel, header.kernel_size, &start, &length);

	if (tables != 1) {
		fprintf(stderr, "touch-firmware: found %d firmware tables, expected 1\n", tables);
		return 1;
	}

	int output = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (output < 0 || write(output, kernel + start, length) != (ssize_t)length || fsync(output) || close(output))
		return fail("cannot write the output file");
	printf("touch firmware: %zu bytes from the Android kernel\n", length);
	return 0;
}
