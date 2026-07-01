#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <ogcsys.h>
#include <gccore.h>
#include <ogc/if_config.h>
#include <ogc/usbstorage.h>
#include <wiiuse/wpad.h>
#include <fat.h>
#include <sys/stat.h>

static void *xfb = NULL;
static GXRModeObj *rmode = NULL;

void init_video() {
	VIDEO_Init();
	WPAD_Init();
	rmode = VIDEO_GetPreferredMode(NULL);
	xfb = MEM_K0_TO_K1(SYS_AllocateFramebuffer(rmode));
	console_init(xfb, 20, 20, rmode->fbWidth, rmode->xfbHeight,
				 rmode->fbWidth * VI_DISPLAY_PIX_SZ);
	VIDEO_Configure(rmode);
	VIDEO_SetNextFramebuffer(xfb);
	VIDEO_SetBlack(FALSE);
	VIDEO_Flush();
	VIDEO_WaitVSync();
}

int http_get(const char *ip, int port, const char *path, char *buf, int maxlen) {
	int sock = socket(AF_INET, SOCK_STREAM, IPPROTO_IP);
	if (sock < 0) return -2;

	struct sockaddr_in sin;
	memset(&sin, 0, sizeof(sin));
	sin.sin_family = AF_INET;
	sin.sin_port = htons(port);
	sin.sin_addr.s_addr = inet_addr(ip);

	if (connect(sock, (struct sockaddr *)&sin, sizeof(sin)) < 0) {
		close(sock);
		return -3;
	}

	char req[512];
	snprintf(req, sizeof(req),
		"GET %s HTTP/1.0\r\n"
		"Host: %s\r\n"
		"Connection: close\r\n\r\n", path, ip);

	send(sock, req, strlen(req), 0);

	int total = 0, r;
	while ((r = recv(sock, buf + total, maxlen - total - 1, 0)) > 0)
		total += r;

	buf[total] = 0;
	close(sock);
	return total;
}

char* get_manifest_value(const char *manifest, const char *key) {
	static char value[256];
	char search[256];
	snprintf(search, sizeof(search), "%s=", key);
	
	char *pos = strstr(manifest, search);
	if (!pos) return NULL;
	
	pos += strlen(search);
	sscanf(pos, "%255[^\n\r]", value);
	return value;
}
int select_storage() {
	int sd_ok = fatInitDefault();
	if (sd_ok) {
		FILE *test = fopen("sd:/.test", "w");
		if (test) {
			fclose(test);
			remove("sd:/.test");
		} else {
			sd_ok = 0;
		}
	}
	
	int usb_ok = fatMountSimple("usb", &__io_usbstorage);
	if (usb_ok) {
		FILE *test = fopen("usb:/.test", "w");
		if (test) {
			fclose(test);
			remove("usb:/.test");
		} else {
			usb_ok = 0;
		}
	}
	
	printf("\033[36mAvailable devices:\033[0m\n");
	
	if (sd_ok) printf("  [1] SD Card\n");
	if (usb_ok) printf("  [2] USB Drive\n");
	
	if (!sd_ok && !usb_ok) {
		printf("\033[31m[ERROR]\033[0m No SD nor USB\n");
		return 0;
	}
	
	printf("\n");
	
	while (1) {
		WPAD_ScanPads();
		u32 pressed = WPAD_ButtonsDown(0);
		
		if (pressed & WPAD_BUTTON_1 && sd_ok) {
			printf("\033[32m[OK]\033[0m SD Card selected\n\n");
			return 1;
		}
		if (pressed & WPAD_BUTTON_2 && usb_ok) {
			printf("\033[32m[OK]\033[0m USB Drive selected\n\n");
			return 2;
		}
		if (pressed & WPAD_BUTTON_HOME) {
			SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
		}
		
		VIDEO_WaitVSync();
	}
}

int main(int argc, char **argv) {
	init_video();

	printf("\n");
	printf("wiizard-installer \033[42m\033[30m v0.0.1 \033[0m\n");
	printf("\n");

	printf("Setting up net...\n");
	char localip[16] = {0}, gateway[16] = {0}, netmask[16] = {0};
	s32 ret = if_config(localip, netmask, gateway, true, 20);
	if (ret < 0) {
		printf("\033[31m[ERROR]\033[0m Net failed: %d\n", ret);
		goto wait;
	}
	printf("\033[32m[OK]\033[0m IP: %s\n\n", localip);

	printf("\033[36mSelecting storage...\033[0m\n");
	{	
		int storage = select_storage();
		if (!storage) goto wait;



		const char *storage_path = (storage == 1) ? "sd:" : "usb:";

 
		printf("\033[36mChecking updates...\033[0m\n");
		char manifest_buf[1024];
		int manifest_size = http_get("192.168.1.23", 8080, "/manifest.txt", manifest_buf, sizeof(manifest_buf));
		
		if (manifest_size < 0) {
			printf("\033[31m[ERROR]\033[0m Couldn't get manifest (%d)\n", manifest_size);
			goto wait;
		}

		char *remote_version = get_manifest_value(manifest_buf, "version");
		char *wad_size_str = get_manifest_value(manifest_buf, "wad_size");
		
		if (!remote_version || !wad_size_str) {
			printf("\033[31m[ERROR]\033[0m Invalid manifest\n");
			goto wait;
		}

		int wad_size = atoi(wad_size_str);
		printf("\033[32m[OK]\033[0m wiizard v%s", remote_version);
		printf("available (%d bytes)\n\n", wad_size);

		printf("\033[33m¿Download and install?\033[0m\n");
		printf("[A] Yes  [B] No\n");

		int confirmed = 0;
		while (1) {
			WPAD_ScanPads();
			u32 pressed = WPAD_ButtonsDown(0);

			if (pressed & WPAD_BUTTON_A) {
				confirmed = 1;
				break;
			}
			if (pressed & WPAD_BUTTON_B) {
				confirmed = 0;
				break;
			}
			if (pressed & WPAD_BUTTON_HOME) {
				SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
			}

			VIDEO_WaitVSync();
		}

		if (!confirmed) {
			printf("Cancelled by the user\n");
			goto wait;
		}

		printf("\033[36mDownloading wiizard...\033[0m\n");
		printf("(this can take a while)\n\n");

		// TODO: descarga en chunks y guardado

		printf("\033[32m[OK]\033[0m Download completed!\n");
	}

wait:
	printf("[HOME] Exit\n");
	while(1) {
		WPAD_ScanPads();
		if (WPAD_ButtonsDown(0) & WPAD_BUTTON_HOME)
			SYS_ResetSystem(SYS_RETURNTOMENU, 0, 0);
		VIDEO_WaitVSync();
	}

	return 0;
}

