#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <errno.h>
#include "tftp.h"
#include "tftp_client.h"


int main() {
    char command[256];
    tftp_client_t client;
    memset(&client, 0, sizeof(client));  // Initialize client structure

    // Main loop for command-line interface
    while (1) {
        printf("tftp> ");
        fgets(command, sizeof(command), stdin);

        // Remove newline character
        command[strcspn(command, "\n")] = 0;

        // Process the command
        process_command(&client, command);
    }

    return 0;
}

// Function to process commands "connect", "get", "put", "quit"
void process_command(tftp_client_t *client, char *command) 
{
    char cmd[16], arg[240];

    // Parse command and argument
    int ret = sscanf(command, "%15s %239s", cmd, arg);

    if (ret < 1) return;

    if (strcmp(cmd, "connect") == 0) 
    {
        if (ret == 2) 
        {
            connect_to_server(client, arg, PORT);
        } else 
        {
            printf("Usage: connect <server_ip>\n");
        }
    } else if (strcmp(cmd, "get") == 0) 
    {
        if (ret == 2) 
        {
            if (client->sockfd == 0) 
            {
                printf("Error: Not connected to any server. Use connect <ip>\n");
            } else 
            {
                get_file(client, arg);
            }
        } 
        else 
        {
            printf("Usage: get <filename>\n");
        }
    } 
    else if (strcmp(cmd, "put") == 0) 
    {
        if (ret == 2) 
        {
            if (client->sockfd == 0) 
            {
                printf("Error: Not connected to any server. Use connect <ip>\n");
            } else 
            {
                put_file(client, arg);
            }
        } 
        else 
        {
            printf("Usage: put <filename>\n");
        }
    } 
    else if (strcmp(cmd, "mode") == 0) 
    {
        if (ret == 2) 
        {
            if (strcmp(arg, "normal") == 0) client -> mode = NORMAL;
            else if (strcmp(arg, "octet") == 0) client->mode = OCTET;
            else if (strcmp(arg, "netascii") == 0) client->mode = NETASCII;
            else { printf("Invalid mode. Use normal, octet, or netascii.\n"); return; }
            printf("Transfer mode set to %s\n", arg);
        } 
        else 
        {
            printf("Usage: mode <normal|octet|netascii>\n");
        }
        return;
    }
    else if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0) 
    {
        disconnect(client);
        printf("Disconnected. Exiting...\n");
        exit(0);
    } 
    else 
    {
        printf("Unknown command. Available: connect, get, put, quit\n");
    }
}

// This function is to initialize socket with given server IP, no packets sent to server in this function
void connect_to_server(tftp_client_t *client, char *ip, int port) {
    if (client->sockfd != 0) {
        close(client->sockfd);
        client->sockfd = 0;
    }

    // Create UDP socket
    client->sockfd = socket(AF_INET, SOCK_DGRAM, 0);
    if (client->sockfd < 0) {
        perror("Socket creation failed");
        return;
    }

    // Set socket timeout for recvfrom()
    struct timeval tv = {TIMEOUT_SEC, 0};
    if (setsockopt(client->sockfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) < 0) {
        perror("setsockopt failed");
        close(client->sockfd);
        client->sockfd = 0;
        return;
    }

    // Set up server address
    memset(&client->server_addr, 0, sizeof(client->server_addr));
    client->server_addr.sin_family = AF_INET;
    client->server_addr.sin_port = htons(port);

    if (inet_pton(AF_INET, ip, &client->server_addr.sin_addr) <= 0) {
        perror("Invalid IP address");
        close(client->sockfd);
        client->sockfd = 0;
        return;
    }

    client->server_len = sizeof(client->server_addr);
    strncpy(client->server_ip, ip, INET_ADDRSTRLEN);

    printf("Connected to server %s:%d\n", ip, port);

}

void put_file(tftp_client_t *client, char *filename) {
    // Send WRQ and then send file data blocks

    FILE *fp = fopen(filename, "rb");
    if (!fp) {
        perror("File open failed");
        return;
    }

    // Send WRQ packet
    send_request(client->sockfd, client->server_addr, filename, WRQ, client->mode);

    // Wait for ACK block 0 from server
    tftp_packet recv_pkt;
    socklen_t addr_len = client->server_len;
    int n = recvfrom(client->sockfd, &recv_pkt, sizeof(recv_pkt), 0,
                     (struct sockaddr *)&client->server_addr, &addr_len);

    if (n < 0) {
        perror("No ACK received for WRQ");
        fclose(fp);
        return;
    }

    if (ntohs(recv_pkt.opcode) != ACK || ntohs(recv_pkt.body.ack_packet.block_number) != 0) {
        printf("Unexpected packet or block number\n");
        fclose(fp);
        return;
    }

    // Start sending DATA packets, block number starts at 1
    uint16_t block = 1;
    int bytes_read;
    while ((bytes_read = fread(recv_pkt.body.data_packet.data, 1, 512, fp)) > 0) {
        recv_pkt.opcode = htons(DATA);
        recv_pkt.body.data_packet.block_number = htons(block);

        int packet_size = 4 + bytes_read; // opcode(2) + block(2) + data

        int sent = sendto(client->sockfd, &recv_pkt, packet_size, 0,
                          (struct sockaddr *)&client->server_addr, client->server_len);
        if (sent < 0) {
            perror("Failed to send DATA packet");
            break;
        }

        // Wait for ACK of this block
        n = recvfrom(client->sockfd, &recv_pkt, sizeof(recv_pkt), 0,
                     (struct sockaddr *)&client->server_addr, &addr_len);
        if (n < 0) {
            perror("Timeout or error receiving ACK");
            break;
        }

        if (ntohs(recv_pkt.opcode) != ACK || ntohs(recv_pkt.body.ack_packet.block_number) != block) {
            printf("Received invalid ACK\n");
            break;
        }

        block++;

        if (bytes_read < 512) break; // Last packet
    }

    fclose(fp);
    printf("File sent successfully\n");
}

void get_file(tftp_client_t *client, char *filename) 
{
    FILE *fp = fopen(filename, "wb");
    if (!fp) {
        perror("File create failed");
        return;
    }
    
    // Send RRQ packet instead of WRQ
    send_request(client->sockfd, client->server_addr, filename, RRQ, client->mode);
    
    tftp_packet recv_pkt, ack_pkt;
    socklen_t addr_len = client->server_len;
    uint16_t expected_block = 1;
    
    while (1) 
    {
        int n = recvfrom(client->sockfd, &recv_pkt, sizeof(recv_pkt), 0,
                         (struct sockaddr *)&client->server_addr, &addr_len);
        if (n < 0) 
        {
            perror("Timeout or error receiving DATA");
            break;
        }
        
        uint16_t opcode = ntohs(recv_pkt.opcode);
        if (opcode == DATA) {
            uint16_t block_num = ntohs(recv_pkt.body.data_packet.block_number);
            if (block_num == expected_block) {
                fwrite(recv_pkt.body.data_packet.data, 1, n - 4, fp); // n-4 is data size
                expected_block++;
                
                // Send ACK
                ack_pkt.opcode = htons(ACK);
                ack_pkt.body.ack_packet.block_number = htons(block_num);
                sendto(client->sockfd, &ack_pkt, 4, 0,
                       (struct sockaddr *)&client->server_addr, client->server_len);
                
                // Last packet if data size < 512 bytes
                if (n < BUFFER_SIZE) break;
            } 
            else 
            {
                // Duplicate packet, resend ACK for last accepted block
                ack_pkt.opcode = htons(ACK);
                ack_pkt.body.ack_packet.block_number = htons(expected_block - 1);
                sendto(client->sockfd, &ack_pkt, 4, 0,
                       (struct sockaddr *)&client->server_addr, client->server_len);
            }
        } 
        else if (opcode == ERROR) 
        {
            printf("Received ERROR packet: %s\n", recv_pkt.body.error_packet.error_msg);
            break;
        } 
        else 
        {
            printf("Unexpected packet received\n");
            break;
        }
    }
    
    fclose(fp);
    printf("File received successfully\n");
}


void disconnect(tftp_client_t *client) {
    // close fd
    if (client->sockfd != 0) {
        close(client->sockfd);
        client->sockfd = 0;
        printf("Socket closed.\n");
    }
   
}
void send_request(int sockfd, struct sockaddr_in server_addr, char *filename, int opcode, transfer_mode_t mode)
{
    tftp_packet packet;
    memset(&packet, 0, sizeof(packet));

    packet.opcode = htons(opcode);
    strncpy(packet.body.request.filename, filename, sizeof(packet.body.request.filename) - 1);
    const char *mode_str;
    if (mode == NORMAL) mode_str = "normal";
    else if (mode == OCTET) mode_str = "octet";
    else mode_str = "netascii";
    strncpy(packet.body.request.mode, mode_str, sizeof(packet.body.request.mode) - 1);
    packet.body.request.mode[sizeof(packet.body.request.mode) - 1] = '\0';  // Ensure null termination


    // Packet format: opcode(2), filename, 0, mode, 0
    // We send it as a raw buffer manually

    // Build buffer dynamically
    unsigned char buffer[BUFFER_SIZE];
    int len = 0;

    // opcode
    uint16_t op = htons(opcode);
    memcpy(buffer, &op, 2);
    len += 2;

    // filename
    int fn_len = strlen(filename);
    memcpy(buffer + len, filename, fn_len);
    len += fn_len;
    buffer[len++] = 0;

    // // mode
    // const char *mode_str;
    // if(mode == NORMAL) mode_str = "normal";
    // else if(mode == OCTET) mode_str = "octet";
    // else mode_str = "netascii";

    int mode_len = strlen(mode_str);
    memcpy(buffer + len, mode_str, mode_len);
    len += mode_len;
    buffer[len++] = 0;

    if (sendto(sockfd, buffer, len, 0, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("sendto failed");
    }

}

void receive_request(int sockfd, struct sockaddr_in server_addr, char *filename, int opcode)
{
    tftp_packet packet;
    socklen_t addr_len = sizeof(server_addr);

    while (1) {
        int n = recvfrom(sockfd, &packet, sizeof(packet), 0, (struct sockaddr *)&server_addr, &addr_len);
        if (n < 0) {
            perror("Error receiving packet");
            return;
        }

        uint16_t recv_opcode = ntohs(packet.opcode);

        if (recv_opcode == opcode) {
            // For example, if opcode is DATA, print received data size
            if (opcode == DATA) {
                uint16_t block_num = ntohs(packet.body.data_packet.block_number);
                printf("Received DATA block %d, size %d bytes\n", block_num, n - 4);
                // Here you could write data to a file or buffer as needed
            } else if (opcode == ACK) {
                uint16_t block_num = ntohs(packet.body.ack_packet.block_number);
                printf("Received ACK for block %d\n", block_num);
            }
            // Break or continue depending on your use case
            break; 
        } else if (recv_opcode == ERROR) {
            printf("Received ERROR packet: %s\n", packet.body.error_packet.error_msg);
            break;
        } else {
            printf("Received unexpected packet opcode %d\n", recv_opcode);
        }
    }
}

//print error message from ERROR packet
void print_error_packet(tftp_packet *packet) {
    if (ntohs(packet->opcode) == ERROR) {
        printf("TFTP ERROR %d: %s\n", ntohs(packet->body.error_packet.error_code), 
               packet->body.error_packet.error_msg);
    }
}

//send ACK packet for given block number
void send_ack(int sockfd, struct sockaddr_in *server_addr, socklen_t addr_len, uint16_t block_num) {
    tftp_packet ack_pkt;
    ack_pkt.opcode = htons(ACK);
    ack_pkt.body.ack_packet.block_number = htons(block_num);

    if (sendto(sockfd, &ack_pkt, 4, 0, (struct sockaddr *)server_addr, addr_len) < 0) {
        perror("Failed to send ACK");
    }
}

//send ERROR packet to server
void send_error_server(int sockfd, struct sockaddr_in *server_addr, socklen_t addr_len, uint16_t error_code, const char *msg) {
    tftp_packet error_pkt;
    error_pkt.opcode = htons(ERROR);
    error_pkt.body.error_packet.error_code = htons(error_code);
    strncpy(error_pkt.body.error_packet.error_msg, msg, sizeof(error_pkt.body.error_packet.error_msg) - 1);
    error_pkt.body.error_packet.error_msg[sizeof(error_pkt.body.error_packet.error_msg) - 1] = '\0';

    size_t msg_len = strlen(error_pkt.body.error_packet.error_msg);

    if (sendto(sockfd, &error_pkt, 4 + msg_len + 1, 0, (struct sockaddr *)server_addr, addr_len) < 0) {
        perror("Failed to send ERROR packet");
    }
}