#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include "tftp.h"
#include "tftp.h"


void send_error(int sockfd, struct sockaddr_in *client_addr, socklen_t client_len, uint16_t error_code, const char *msg) {
    tftp_packet error_pkt;
    memset(&error_pkt, 0, sizeof(error_pkt));
    error_pkt.opcode = htons(ERROR);
    error_pkt.body.error_packet.error_code = htons(error_code);
    strncpy(error_pkt.body.error_packet.error_msg, msg, sizeof(error_pkt.body.error_packet.error_msg) - 1);

    sendto(sockfd, &error_pkt, 4 + strlen(msg) + 1, 0, (struct sockaddr *)client_addr, client_len);
}


void send_file(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, transfer_mode_t mode) {
    FILE *fp = fopen(filename, "rb");
    if (!fp) {
        perror("File open error");
        send_error(sockfd, &client_addr, client_len, 1, "File not found");
        return;
    }

    uint16_t block_num = 1;
    tftp_packet packet;
    socklen_t addr_len = client_len;
    ssize_t n;

    if (mode == NORMAL) {
        int bytes_read;
        do {
            memset(&packet, 0, sizeof(packet));
            packet.opcode = htons(DATA);
            packet.body.data_packet.block_number = htons(block_num);

            bytes_read = fread(packet.body.data_packet.data, 1, 512, fp);
            if (bytes_read < 0) {
                perror("File read error");
                fclose(fp);
                return;
            }

            printf("Sending NORMAL mode block #%d with %d bytes\n", block_num, bytes_read);

            n = sendto(sockfd, &packet, 4 + bytes_read, 0, (struct sockaddr *)&client_addr, client_len);
            // Wait for ACK for block_num
            while (1) {
                tftp_packet ack_pkt;
                ssize_t r = recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0, (struct sockaddr *)&client_addr, &addr_len);
                if (r < 0) {
                    perror("recvfrom error");
                    fclose(fp);
                    return;
                }
                if (ntohs(ack_pkt.opcode) == ACK && ntohs(ack_pkt.body.ack_packet.block_number) == block_num) {
                    break;
                } else if (ntohs(ack_pkt.opcode) == ERROR) {
                    fprintf(stderr, "Received ERROR from client: %s\n", ack_pkt.body.error_packet.error_msg);
                    fclose(fp);
                    return;
                }
            }
            block_num++;
        } while (bytes_read == 512);

    } else if (mode == OCTET) {
        int byte;
        do {
            byte = fgetc(fp);
            if (byte == EOF) break;

            memset(&packet, 0, sizeof(packet));
            packet.opcode = htons(DATA);
            packet.body.data_packet.block_number = htons(block_num);
            packet.body.data_packet.data[0] = (char)byte;

            printf("Sending OCTET mode block #%d byte: 0x%02X ('%c')\n", block_num, byte, (byte >= 32 && byte <= 126) ? byte : '.');

            n = sendto(sockfd, &packet, 5, 0, (struct sockaddr *)&client_addr, client_len);
            // Wait for ACK
            while (1) {
                tftp_packet ack_pkt;
                ssize_t r = recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0, (struct sockaddr *)&client_addr, &addr_len);
                if (r < 0) {
                    perror("recvfrom error");
                    fclose(fp);
                    return;
                }
                if (ntohs(ack_pkt.opcode) == ACK && ntohs(ack_pkt.body.ack_packet.block_number) == block_num) {
                    break;
                } else if (ntohs(ack_pkt.opcode) == ERROR) {
                    fprintf(stderr, "Received ERROR from client: %s\n", ack_pkt.body.error_packet.error_msg);
                    fclose(fp);
                    return;
                }
            }
            block_num++;
        } while (1);

    } else if (mode == NETASCII) {
        char netascii_buf[512];
        int netascii_len = 0;
        int byte;

        while ((byte = fgetc(fp)) != EOF) {
            if (byte == '\n') {
                if (netascii_len <= 510) {
                    netascii_buf[netascii_len++] = '\r';
                    netascii_buf[netascii_len++] = '\n';
                    printf("NETASCII mode: replaced '\\n' with '\\r\\n' at buffer offset %d\n", netascii_len - 2);
                } else {
                    // Buffer is full with just enough space for CRLF sequence, flush!
                    memset(&packet, 0, sizeof(packet));
                    packet.opcode = htons(DATA);
                    packet.body.data_packet.block_number = htons(block_num);
                    memcpy(packet.body.data_packet.data, netascii_buf, netascii_len);

                    printf("Sending NETASCII mode block #%d with %d bytes\n", block_num, netascii_len);

                    n = sendto(sockfd, &packet, 4 + netascii_len, 0, (struct sockaddr *)&client_addr, client_len);
                    // Wait for ACK
                    while (1) {
                        tftp_packet ack_pkt;
                        ssize_t r = recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0, (struct sockaddr *)&client_addr, &addr_len);
                        if (r < 0) {
                            perror("recvfrom error");
                            fclose(fp);
                            return;
                        }
                        if (ntohs(ack_pkt.opcode) == ACK && ntohs(ack_pkt.body.ack_packet.block_number) == block_num) {
                            break;
                        } else if (ntohs(ack_pkt.opcode) == ERROR) {
                            fprintf(stderr, "Received ERROR from client: %s\n", ack_pkt.body.error_packet.error_msg);
                            fclose(fp);
                            return;
                        }
                    }
                    block_num++;
                    netascii_len = 0;
                    netascii_buf[netascii_len++] = '\r';
                    netascii_buf[netascii_len++] = '\n';
                    printf("NETASCII mode: replaced '\\n' with '\\r\\n' at buffer offset %d\n", netascii_len - 2);
                }
            } else {
                if (netascii_len < 512) {
                    netascii_buf[netascii_len++] = (char)byte;
                } else {
                    // Buffer is full, flush!
                    memset(&packet, 0, sizeof(packet));
                    packet.opcode = htons(DATA);
                    packet.body.data_packet.block_number = htons(block_num);
                    memcpy(packet.body.data_packet.data, netascii_buf, netascii_len);

                    printf("Sending NETASCII mode block #%d with %d bytes\n", block_num, netascii_len);

                    n = sendto(sockfd, &packet, 4 + netascii_len, 0, (struct sockaddr *)&client_addr, client_len);
                    // Wait for ACK
                    while (1) {
                        tftp_packet ack_pkt;
                        ssize_t r = recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0, (struct sockaddr *)&client_addr, &addr_len);
                        if (r < 0) {
                            perror("recvfrom error");
                            fclose(fp);
                            return;
                        }
                        if (ntohs(ack_pkt.opcode) == ACK && ntohs(ack_pkt.body.ack_packet.block_number) == block_num) {
                            break;
                        } else if (ntohs(ack_pkt.opcode) == ERROR) {
                            fprintf(stderr, "Received ERROR from client: %s\n", ack_pkt.body.error_packet.error_msg);
                            fclose(fp);
                            return;
                        }
                    }
                    block_num++;
                    netascii_len = 0;
                    netascii_buf[netascii_len++] = (char)byte;
                }
            }
        }

        // Flush any remaining data in buffer as a final block
        if (netascii_len > 0) {
            memset(&packet, 0, sizeof(packet));
            packet.opcode = htons(DATA);
            packet.body.data_packet.block_number = htons(block_num);
            memcpy(packet.body.data_packet.data, netascii_buf, netascii_len);

            printf("Sending NETASCII mode block #%d with %d bytes (final)\n", block_num, netascii_len);

            n = sendto(sockfd, &packet, 4 + netascii_len, 0, (struct sockaddr *)&client_addr, client_len);
            // Wait for ACK
            while (1) {
                tftp_packet ack_pkt;
                ssize_t r = recvfrom(sockfd, &ack_pkt, sizeof(ack_pkt), 0, (struct sockaddr *)&client_addr, &addr_len);
                if (r < 0) {
                    perror("recvfrom error");
                    fclose(fp);
                    return;
                }
                if (ntohs(ack_pkt.opcode) == ACK && ntohs(ack_pkt.body.ack_packet.block_number) == block_num) {
                    break;
                } else if (ntohs(ack_pkt.opcode) == ERROR) {
                    fprintf(stderr, "Received ERROR from client: %s\n", ack_pkt.body.error_packet.error_msg);
                    fclose(fp);
                    return;
                }
            }
        }
    }

    fclose(fp);
    printf("File sent successfully.\n");
}



void receive_file(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, transfer_mode_t mode) {
    FILE *fp = fopen(filename, "wb");
    if (!fp) {
        perror("File open error");
        send_error(sockfd, &client_addr, client_len, 2, "Access violation");
        return;
    }

    uint16_t expected_block = 1;
    tftp_packet packet, ack_pkt;
    socklen_t addr_len = client_len;
    ssize_t n;
    size_t total_bytes_received = 0;

    // Send initial ACK for block 0 to start transfer
    memset(&ack_pkt, 0, sizeof(ack_pkt));
    ack_pkt.opcode = htons(ACK);
    ack_pkt.body.ack_packet.block_number = htons(0);
    sendto(sockfd, &ack_pkt, 4, 0, (struct sockaddr *)&client_addr, client_len);

    while (1) {
        n = recvfrom(sockfd, &packet, sizeof(packet), 0, (struct sockaddr *)&client_addr, &addr_len);
        if (n < 0) {
            perror("recvfrom error");
            fclose(fp);
            return;
        }

        if (ntohs(packet.opcode) == DATA && ntohs(packet.body.data_packet.block_number) == expected_block) {
            size_t data_len = n - 4; // subtract header

            if (mode == NORMAL || mode == OCTET) {
                if (fwrite(packet.body.data_packet.data, 1, data_len, fp) != data_len) {
                    perror("File write error");
                    send_error(sockfd, &client_addr, client_len, 3, "Disk full or allocation exceeded");
                    fclose(fp);
                    return;
                }
            }
            else if (mode == NETASCII) {
                for (size_t i = 0; i < data_len; i++) {
                    if (packet.body.data_packet.data[i] == '\r' && i + 1 < data_len && packet.body.data_packet.data[i + 1] == '\n') {
                        fputc('\n', fp);
                        i++;
                    } else {
                        fputc(packet.body.data_packet.data[i], fp);
                    }
                }
            }

            total_bytes_received += data_len;

            // Print progress: after each data packet, print bytes received and partial info about remaining
            printf("Received block %d: %zu bytes, total received: %zu bytes\n", expected_block, data_len, total_bytes_received);
            // Since total size unknown, omit remaining bytes or estimate if you have file size

            // Send ACK
            memset(&ack_pkt, 0, sizeof(ack_pkt));
            ack_pkt.opcode = htons(ACK);
            ack_pkt.body.ack_packet.block_number = htons(expected_block);
            sendto(sockfd, &ack_pkt, 4, 0, (struct sockaddr *)&client_addr, client_len);

            if (data_len < 512) {
                // last packet, complete
                break;
            }
            expected_block++;
        }
        else if (ntohs(packet.opcode) == ERROR) {
            fprintf(stderr, "Received ERROR from client: %s\n", packet.body.error_packet.error_msg);
            fclose(fp);
            return;
        }
        else {
            // Ignore unexpected packets or duplicate blocks
        }
    }

    fclose(fp);
    printf("File received successfully, total %zu bytes.\n", total_bytes_received);
}
