use std::{io::Write, net::SocketAddr, time::Duration};

use iroh::{Endpoint, EndpointAddr, EndpointId, RelayMode, endpoint::presets};

const ALPN: &[u8] = b"xos-net-p2p/interop/1";
const MESSAGE: &[u8] = b"QUIC interop";

#[tokio::main(flavor = "current_thread")]
async fn main() {
    tokio::time::timeout(Duration::from_secs(10), run())
        .await
        .expect("direct connection timed out");
}

async fn run() {
    let args: Vec<_> = std::env::args().collect();
    let endpoint = Endpoint::builder(presets::Minimal)
        .relay_mode(RelayMode::Disabled)
        .alpns(vec![ALPN.to_vec()])
        .bind()
        .await
        .unwrap();
    if args[1] == "server" {
        let port = endpoint
            .bound_sockets()
            .iter()
            .find(|addr| addr.is_ipv4())
            .unwrap()
            .port();
        println!("{} {}", endpoint.id(), port);
        std::io::stdout().flush().unwrap();
        let connection = endpoint.accept().await.unwrap().await.unwrap();
        let (mut send, mut recv) = connection.accept_bi().await.unwrap();
        let message = recv.read_to_end(1024).await.unwrap();
        assert_eq!(message, MESSAGE);
        send.write_all(&message).await.unwrap();
        send.finish().unwrap();
        connection.closed().await;
    } else {
        let id: EndpointId = args[2].parse().unwrap();
        let address: SocketAddr = format!("127.0.0.1:{}", args[3]).parse().unwrap();
        let remote = EndpointAddr::new(id).with_ip_addr(address);
        let connection = endpoint.connect(remote, ALPN).await.unwrap();
        assert_eq!(connection.remote_id(), id);
        let (mut send, mut recv) = connection.open_bi().await.unwrap();
        send.write_all(MESSAGE).await.unwrap();
        send.finish().unwrap();
        assert_eq!(recv.read_to_end(1024).await.unwrap(), MESSAGE);
        connection.close(0u32.into(), b"");
    }
    endpoint.close().await;
}
