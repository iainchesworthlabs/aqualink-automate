// SPDX-License-Identifier: GPL-2.0+
/*
 * panel_start: check that this is a P156W frame, then start Linux from the card.
 *
 * Some frames look the same but have a different board, where the voltages of
 * our kernel would be wrong. The Android on the internal storage names the
 * board, so read that name first. Nothing in this U-Boot can write to a disk.
 */
#include <blk.h>
#include <clk.h>
#include <command.h>
#include <dm.h>
#include <env.h>
#include <malloc.h>
#include <memalign.h>
#include <mapmem.h>
#include <mmc.h>
#include <fs.h>
#include <part.h>
#include <time.h>
#include <asm/global_data.h>
#include <asm/arch-rockchip/clock.h>
#include <dt-bindings/clock/px30-cru.h>
#include <linux/libfdt.h>
#include <linux/sizes.h>

DECLARE_GLOBAL_DATA_PTR;

static const char BOARD[] = "rockchip,rk3326-rf102g-lp3-v10";
static const char LINUX_ARGUMENTS[] =
	"console=tty1 consoleblank=0 loglevel=6 clk_ignore_unused watchdog.open_timeout=120";

enum {
	FIT_ADDRESS = 0x10000000,
	PIXEL_CLOCK = 149600000,	/* the same as in the panel driver of our kernel */
	DESCRIPTION_MAX = SZ_4M,
};

struct android_header {
	char magic[8];
	u32 kernel_size, kernel_addr, ramdisk_size, ramdisk_addr;
	u32 second_size, second_addr, tags_addr, page_size;
};

static int open_part(int number, const char *name, struct blk_desc **disk,
		     struct disk_partition *part)
{
	struct mmc *mmc = find_mmc_device(number);

	if (!mmc || mmc_init(mmc))
		return -ENODEV;
	*disk = mmc_get_blk_desc(mmc);
	return part_get_info_by_name(*disk, name, part) < 0 ? -ENOENT : 0;
}

/* The board name is in the hardware description, the second part of the Android start image. */
static bool names_board(struct blk_desc *disk, struct disk_partition *part)
{
	ALLOC_CACHE_ALIGN_BUFFER(u8, first, 512);
	struct android_header *header = (struct android_header *)first;
	ulong page, at, size, i;
	char *data;
	bool found = false;

	if (blk_dread(disk, part->start, 1, first) != 1 ||
	    memcmp(header->magic, "ANDROID!", 8))
		return false;
	page = header->page_size;
	if (page < 2048 || page > 16384 || page & (page - 1) ||
	    header->kernel_size > SZ_128M || header->ramdisk_size > SZ_128M)
		return false;
	at = (page + ALIGN(header->kernel_size, page) + ALIGN(header->ramdisk_size, page)) / 512;
	size = min_t(ulong, header->second_size, DESCRIPTION_MAX) / 512;
	if (!size || at + size > part->size)
		return false;
	data = memalign(ARCH_DMA_MINALIGN, size * 512);
	if (!data)
		return false;
	if (blk_dread(disk, part->start + at, size, data) == size)
		/* The final zero belongs to the name, so a longer name does not match. */
		for (i = 0; !found && i + sizeof(BOARD) <= size * 512; i++)
			found = !memcmp(data + i, BOARD, sizeof(BOARD));
	free(data);
	return found;
}

static bool right_board(void)
{
	static const char * const parts[] = { "boot", "recovery" };
	struct disk_partition part;
	struct blk_desc *disk;
	int i;

	for (i = 0; i < ARRAY_SIZE(parts); i++)
		if (!open_part(0, parts[i], &disk, &part) && names_board(disk, &part))
			return true;
	return false;
}

/* Read the system from the partition "boot" of the card. Return its size, or 0. */
static ulong read_system(void *fit)
{
	struct disk_partition part;
	struct blk_desc *disk;
	ulong blocks;

	if (open_part(1, "boot", &disk, &part) || blk_dread(disk, part.start, 1, fit) != 1 ||
	    fdt_check_header(fit))
		return 0;
	/* The FIT holds its data itself, so the size in the header covers everything. */
	blocks = DIV_ROUND_UP(fdt_totalsize(fit), 512);
	if (blocks > part.size || blk_dread(disk, part.start, blocks, fit) != blocks)
		return 0;
	return blocks * 512;
}

/*
 * For a test with kexec on a card that has the loader of the frame. The system
 * is a file on the log partition. The secure firmware of the frame still uses
 * the memory at 0x8400000, so give Linux only the memory after it.
 */
static ulong read_file(void)
{
	struct disk_partition part;
	struct blk_desc *disk;
	char number[16];
	loff_t size = 0;
	int found;

	gd->bd->bi_dram[0].size -= 0xa200000 - gd->bd->bi_dram[0].start;
	gd->bd->bi_dram[0].start = 0xa200000;
	if (open_part(1, "testlog", &disk, &part))
		return 0;
	found = part_get_info_by_name(disk, "testlog", &part);
	snprintf(number, sizeof(number), "1:%x", found);
	if (fs_set_blk_dev("mmc", number, FS_TYPE_FAT) ||
	    fs_read("start.fit", FIT_ADDRESS, 0, 0, &size))
		return 0;
	return size;
}

/*
 * Linux keeps the source of the pixel clock. If this source is not an exact
 * multiple, Linux uses the fractional divider, and the clock is then not steady
 * enough for the display bridge.
 */
static void set_pixel_clock(void)
{
	struct clk clk = { .id = DCLK_VOPB };
	ulong rate = 0;

	if (!rockchip_get_clk(&clk.dev))
		rate = clk_set_rate(&clk, PIXEL_CLOCK);
	/* U-Boot reads the source in whole MHz, so the answer is not exact. */
	if (rate / 1000000 != PIXEL_CLOCK / 1000000)
		printf("The pixel clock is %ld Hz.\n", rate);
}

static int do_panel_start(struct cmd_tbl *cmdtp, int flag, int argc, char *const argv[])
{
	void *fit = map_sysmem(FIT_ADDRESS, 0);
	char arguments[256], command[24];
	ulong checked, size;

	/* Without a serial console or a picture, stop here. The watchdog tries again. */
	if (IS_ENABLED(CONFIG_ARZOPA_CHECK_BOARD) && !right_board()) {
		printf("This frame does not have the board %s.\n", BOARD);
		return CMD_RET_FAILURE;
	}
	set_pixel_clock();
	checked = (ulong)get_timer(0);
	size = IS_ENABLED(CONFIG_ARZOPA_START_FILE) ? read_file() : read_system(fit);
	if (!size) {
		printf("There is no system on the card.\n");
		return CMD_RET_FAILURE;
	}
	/* Linux sees these times in /proc/cmdline. */
	snprintf(arguments, sizeof(arguments), "%s panel.loader=checked:%lu,read:%lu,size:%lu",
		 LINUX_ARGUMENTS, checked, (ulong)get_timer(0), size);
	env_set("bootargs", arguments);
	snprintf(command, sizeof(command), "bootm %x", FIT_ADDRESS);
	return run_command(command, 0);
}

U_BOOT_CMD(panel_start, 1, 0, do_panel_start, "check the frame and start Linux from the card", "");
