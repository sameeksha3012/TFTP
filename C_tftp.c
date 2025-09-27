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

void send_file(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, char *filename, transfer_mode_t mode) 
{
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
                send_error(sockfd, &client_addr, client_len, 0, "File read error");
                fclose(fp);
                return;
            }

            n = sendto(sockfd, &packet, 4 + bytes_read, 0, (struct sockaddr *)&client_addr, client_len);
            if (n < 0) {
                perror("Sendto failed");
                fclose(fp);
                return;
            }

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
    }
    else if (mode == OCTET) {
        int byte;
        do {
            byte = fgetc(fp);
            if (byte == EOF) break;
            memset(&packet, 0, sizeof(packet));
            packet.opcode = htons(DATA);
            packet.body.data_packet.block_number = htons(block_num);
            packet.body.data_packet.data[0] = (char)byte;

            n = sendto(sockfd, &packet, 5, 0, (struct sockaddr *)&client_addr, client_len);
            if (n < 0) {
                perror("Sendto failed");
                fclose(fp);
                return;
            }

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
    }
    else if (mode == NETASCII) {
        char netascii_buf[512];
        int netascii_len = 0;
        int byte;
        while ((byte = fgetc(fp)) != EOF) {
            if (byte == '\n') {
                if (netascii_len <= 510) 
                {
                    netascii_buf[netascii_len++] = '\r';
                    netascii_buf[netascii_len++] = '\n';
                } else {
                    // Flush buffer
                    memset(&packet, 0, sizeof(packet));
                    packet.opcode = htons(DATA);
                    packet.body.data_packet.block_number = htons(block_num);
                    memcpy(packet.body.data_packet.data, netascii_buf, netascii_len);

                    n = sendto(sockfd, &packet, 4 + netascii_len, 0, (struct sockaddr *)&client_addr, client_len);
                    if (n < 0) {
                        perror("Sendto failed");
                        fclose(fp);
                        return;
                    }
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
                }
            } else {
                if (netascii_len < 512) {
                    netascii_buf[netascii_len++] = (char)byte;
                } else {
                    // Flush buffer
                    memset(&packet, 0, sizeof(packet));
                    packet.opcode = htons(DATA);
                    packet.body.data_packet.block_number = htons(block_num);
                    memcpy(packet.body.data_packet.data, netascii_buf, netascii_len);

                    n = sendto(sockfd, &packet, 4 + netascii_len, 0, (struct sockaddr *)&client_addr, client_len);
                    if (n < 0) {
                        perror("Sendto failed");
                        fclose(fp);
                        return;
                    }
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
        // Flush remaining data
        if (netascii_len > 0) {
            memset(&packet, 0, sizeof(packet));
            packet.opcode = htons(DATA);
            packet.body.data_packet.block_number = htons(block_num);
            memcpy(packet.body.data_packet.data, netascii_buf, netascii_len);

            n = sendto(sockfd, &packet, 4 + netascii_len, 0, (struct sockaddr *)&client_addr, client_len);
            if (n < 0) {
                perror("Sendto failed");
                fclose(fp);
                return;
            }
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
            size_t data_len = n - 4;

            if (mode == NORMAL || mode == OCTET) {
                // For NORMAL and OCTET, simply write the data as is
                if (fwrite(packet.body.data_packet.data, 1, data_len, fp) != data_len) {
                    perror("File write error");
                    send_error(sockfd, &client_addr, client_len, 3, "Disk full or allocation exceeded");
                    fclose(fp);
                    return;
                }
            } else if (mode == NETASCII) {
                // Convert \r\n to \n while writing
                for (size_t i = 0; i < data_len; i++) {
                    if (packet.body.data_packet.data[i] == '\r' && 
                        i + 1 < data_len && packet.body.data_packet.data[i + 1] == '\n') {
                        fputc('\n', fp);
                        i++;  // skip the '\n'
                    } else {
                        fputc(packet.body.data_packet.data[i], fp);
                    }
                }
            }

            // Send ACK for the block
            memset(&ack_pkt, 0, sizeof(ack_pkt));
            ack_pkt.opcode = htons(ACK);
            ack_pkt.body.ack_packet.block_number = htons(expected_block);
            sendto(sockfd, &ack_pkt, 4, 0, (struct sockaddr *)&client_addr, client_len);

            if (data_len < 512) {
                // Last packet received
                break;
            }
            expected_block++;
        } else if (ntohs(packet.opcode) == ERROR) {
            fprintf(stderr, "Received ERROR from client: %s\n", packet.body.error_packet.error_msg);
            fclose(fp);
            return;
        }
        // else ignore wrong block number or unexpected packets
    }

    fclose(fp);
    printf("File received successfully.\n");
}