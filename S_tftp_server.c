#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/time.h>
#include "tftp.h"

// Handle RRQ and WRQ
void handle_client(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, tftp_packet *packet);

int main() {
    int sockfd;
    struct sockaddr_in server_addr, client_addr;
    socklen_t client_len = sizeof(client_addr);
    tftp_packet packet;

    // 1. Create UDP socket
    if ((sockfd = socket(AF_INET, SOCK_DGRAM, 0)) < 0) {
        perror("Socket creation failed");
        exit(EXIT_FAILURE);
    }

    // 2. Set socket timeout option
    struct timeval timeout;
    timeout.tv_sec = TIMEOUT_SEC;
    timeout.tv_usec = 0;
    if (setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0) {
        perror("Set socket timeout failed");
        close(sockfd);
        exit(EXIT_FAILURE);
    }

    // 3. Set up server address
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = INADDR_ANY; // Accept connections from any IP
    server_addr.sin_port = htons(PORT);

    // 4. Bind the socket
    if (bind(sockfd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("Bind failed");
        close(sockfd);
        exit(EXIT_FAILURE);
    }

    //printf("TFTP Server listening on port %d...\n", PORT);

    // 5. Main loop to handle incoming requests
    while (1) {
        int n = recvfrom(sockfd, &packet, sizeof(tftp_packet), 0, (struct sockaddr *)&client_addr, &client_len);
        if (n < 0) {
            //perror("Receive failed or timeout occurred");
            continue;
        }

        handle_client(sockfd, client_addr, client_len, &packet);
    }

    close(sockfd);
    return 0;
}

// Function to handle RRQ (Read) and WRQ (Write) packets
void handle_client(int sockfd, struct sockaddr_in client_addr, socklen_t client_len, tftp_packet *packet) 
{
    transfer_mode_t mode;
    if (strcmp(packet->body.request.mode, "normal") == 0) mode = NORMAL;
    else if (strcmp(packet->body.request.mode, "octet") == 0) mode = OCTET;
    else if (strcmp(packet->body.request.mode, "netascii") == 0) mode = NETASCII;
    else mode = NORMAL; // Default

    switch (ntohs(packet->opcode)) 
    {
        case RRQ:
            //printf("[Server] Read request received for file: %s\n", packet->body.request.filename);
            send_file(sockfd, client_addr, client_len, packet->body.request.filename, mode);        
            break;

        case WRQ:
            //printf("[Server] Write request received for file: %s\n", packet->body.request.filename);
            receive_file(sockfd, client_addr, client_len, packet->body.request.filename, mode);
            break;

        default:
            //printf("[Server] Invalid request opcode: %d\n", ntohs(packet->opcode));
            break;
    }
}



