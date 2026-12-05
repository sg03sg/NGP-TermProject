#include "ClientApp.h"

#include <cstdio>
#include <cstdlib>

#define SERVERIP   "127.0.0.1"
#define SERVERPORT 9000

// 접속 정보를 읽어 ClientApp 실행
int main(int argc, char* argv[])
{
	const char* serverip = SERVERIP;
	int port = SERVERPORT;
	if (argc >= 2) serverip = argv[1];
	if (argc >= 3) port = atoi(argv[2]);

	if (port <= 0 || port > 65535) {
		printf("잘못된 포트 번호: %s\n", argv[2]);
		return 1;
	}

	ClientApp app(serverip, (unsigned short)port);
	if (!app.Initialize()) return 1;

	GameFramework::Run(app.Window(), &app);
	app.Shutdown();
	return 0;
}
