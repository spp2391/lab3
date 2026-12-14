# Lab3 : 쓰레드, 소켓, GUI 프로그래밍

| 폴더 | 파일 | 내용 |
|---|---|---|
| thread | t1_thread_basics.c | 쓰레드 생성/join, 경쟁 상태, mutex, atomic |
| thread | t2_bounded_buffer.c | 생산자·소비자 (제한 버퍼) `./t2_bounded_buffer 3 2 8` |
| thread | t3_pingpong.c | 부모/자식 1초 번갈아 hello |
| socket | s1_echo_* | TCP 에코 서버/클라이언트 |
| socket | s2_chat_* | select 다중 클라이언트 채팅 |
| socket | s3_webserver.c, www/ | GET/POST/CGI 웹서버 |
| gui | g1_gtk_basic.c, g2_gtk_editor.c | GTK4 기본, 텍스트 편집기 |
| messenger | m_server.c, m_client_gtk.c | 방/가입/파일전송 GUI 메신저 |

빌드: `sudo apt install build-essential libgtk-4-dev pkg-config` 후 `make`
메신저: `cd messenger && ./m_server` 후 다른 터미널에서 `./m_client_gtk` (여러 개)
웹서버: `cd socket && ./s3_webserver 8080 ./www` → http://localhost:8080/
