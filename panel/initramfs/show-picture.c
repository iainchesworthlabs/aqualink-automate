/* Show a picture in the middle of the screen, and give the rest of the screen the colour of its first pixel.
 *
 * usage: show-picture <file .ppm>
 *
 * The file is a binary PPM (P6) without comments. The screen must have 32 bits for each pixel.
 */
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int fail(const char *text)
{
	fprintf(stderr, "show-picture: %s\n", text);
	return 1;
}

static uint32_t colour(const struct fb_var_screeninfo *screen, const uint8_t *pixel)
{
	return (uint32_t)pixel[0] << screen->red.offset | (uint32_t)pixel[1] << screen->green.offset |
	       (uint32_t)pixel[2] << screen->blue.offset;
}

int main(int argc, char **argv)
{
	struct fb_var_screeninfo screen;
	struct fb_fix_screeninfo memory;
	unsigned int width, height;

	FILE *file = argc == 2 ? fopen(argv[1], "rb") : NULL;

	if (!file || fscanf(file, "P6 %u %u 255", &width, &height) != 2 || fgetc(file) == EOF ||
	    !width || !height || width > 4096 || height > 4096)
		return fail("cannot read the picture");

	uint8_t *picture = malloc((size_t)width * height * 3);

	if (!picture || fread(picture, (size_t)width * 3, height, file) != height)
		return fail("the picture is not complete");

	int output = open("/dev/fb0", O_RDWR | O_CLOEXEC);

	if (output < 0 || ioctl(output, FBIOGET_VSCREENINFO, &screen) || ioctl(output, FBIOGET_FSCREENINFO, &memory))
		return fail("there is no screen");
	if (screen.bits_per_pixel != 32 || width > screen.xres || height > screen.yres)
		return fail("the picture does not fit the screen");

	uint32_t *line = malloc((size_t)screen.xres * 4);
	unsigned int left = (screen.xres - width) / 2, top = (screen.yres - height) / 2;

	if (!line)
		return fail("there is no memory");
	for (unsigned int y = 0; y < screen.yres; y++) {
		/* The console can move the visible part of its memory. */
		off_t at = (off_t)(screen.yoffset + y) * memory.line_length + (off_t)screen.xoffset * 4;

		for (unsigned int x = 0; x < screen.xres; x++) {
			int inside = y >= top && y - top < height && x >= left && x - left < width;

			line[x] = colour(&screen, inside ? picture + ((size_t)(y - top) * width + x - left) * 3 : picture);
		}
		if (pwrite(output, line, (size_t)screen.xres * 4, at) != (ssize_t)screen.xres * 4)
			return fail("cannot write to the screen");
	}
	return 0;
}
