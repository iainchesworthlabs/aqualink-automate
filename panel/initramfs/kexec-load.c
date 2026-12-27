/* Start another Linux kernel from this one: kexec-load <kernel> <initramfs> <command line>
 * The kernel reads the files itself (kexec_file_load), so no other tool is necessary.
 */
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/reboot.h>
#include <sys/syscall.h>
#include <unistd.h>

int main(int argc, char **argv)
{
	if (argc != 4) {
		fprintf(stderr, "usage: kexec-load <kernel> <initramfs> <command line>\n");
		return 2;
	}

	int kernel = open(argv[1], O_RDONLY | O_CLOEXEC);
	int ramdisk = open(argv[2], O_RDONLY | O_CLOEXEC);

	if (kernel < 0 || ramdisk < 0) {
		perror("kexec-load: open");
		return 1;
	}
	if (syscall(SYS_kexec_file_load, kernel, ramdisk, strlen(argv[3]) + 1, argv[3], 0UL)) {
		perror("kexec-load: load");
		return 1;
	}
	sync();
	reboot(RB_KEXEC);
	perror("kexec-load: start");
	return 1;
}
