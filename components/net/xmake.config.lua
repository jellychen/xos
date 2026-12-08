-- Set a feature to false to exclude it from the Net build.
NET_PROTOCOLS = {
    http      = true, -- HTTP(S) client and downloader
    websocket = true, -- WS and WSS
    dns       = true, -- DNS over HTTPS
    ping      = true, -- ICMP reachability and HTTP(S) URL probes when HTTP is enabled
    dhcp      = true, -- DHCPv4
    ntp       = true, -- Network time queries
    snmp      = true, -- SNMP queries
    ssdp      = true, -- SSDP local device and service discovery
    mqtt      = true, -- MQTT and MQTTS
    ftp       = true, -- FTP and FTPS
    sftp      = true, -- SFTP file transfers via libcurl and libssh2
    smtp      = true, -- SMTP and SMTPS
    imap      = true, -- IMAP and IMAPS
    pop3      = true, -- POP3 and POP3S
    ssh       = true, -- SSH command execution via libssh2
    smb       = true, -- SMB2 and SMB3 via libsmb2
    arp       = true, -- ARP packet decoder
    icmp      = true, -- ICMPv4 and ICMPv6 packet decoder
    capture   = true, -- Native and offline capture of enabled packet types
}
