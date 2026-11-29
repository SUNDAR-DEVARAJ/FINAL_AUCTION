/*
 * File: socket_manager.h
 * Purpose: Public interface for the TCP socket manager.
 */

#ifndef SOCKET_MANAGER_H
#define SOCKET_MANAGER_H

int socket_manager_run(int listener_fd, int signal_read_fd);

#endif
