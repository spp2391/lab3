# Lab3 전체 빌드:  make        (정리: make clean)
CC      = gcc
CFLAGS  = -Wall -O2
GTK     = $(shell pkg-config --cflags --libs gtk4)

THREADS = thread/t1_thread_basics thread/t2_bounded_buffer thread/t3_pingpong
SOCKETS = socket/s1_echo_server socket/s1_echo_client socket/s2_chat_server socket/s2_chat_client socket/s3_webserver
GUIS    = gui/g1_gtk_basic gui/g2_gtk_editor messenger/m_client_gtk
PLAIN   = messenger/m_server

all: $(THREADS) $(SOCKETS) $(PLAIN) $(GUIS)

$(THREADS): %: %.c
	$(CC) $(CFLAGS) -o $@ $< -lpthread
$(SOCKETS) $(PLAIN): %: %.c
	$(CC) $(CFLAGS) -o $@ $<
$(GUIS): %: %.c
	$(CC) $(CFLAGS) -o $@ $< $(GTK)

clean:
	rm -f $(THREADS) $(SOCKETS) $(PLAIN) $(GUIS)
	rm -rf messenger/users.txt messenger/uploads messenger/downloads
.PHONY: all clean
