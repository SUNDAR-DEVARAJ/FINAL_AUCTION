/*
 * File: net_client.h
 * Purpose: Public interface for shared TCP client functions.
 */

#ifndef NET_CLIENT_H
#define NET_CLIENT_H

#include <stddef.h>

int connect_to_server(int argc, char **argv);
int send_command(int fd, const char *command);
int read_line(int fd, char *buffer, size_t capacity);
int read_response_line(int fd, char *buffer, size_t capacity);
void display_server_event(const char *line);
void print_response_stream(int fd, const char *first_line);
void input_line(const char *prompt, char *buffer, size_t capacity);
int wait_for_input_or_event(int fd, const char *prompt, char *buffer, size_t capacity);
void input_secret(const char *prompt, char *buffer, size_t capacity);

#endif
