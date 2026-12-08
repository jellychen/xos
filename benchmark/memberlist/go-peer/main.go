// Runs an upstream Go memberlist peer for the cross-language interoperability test.
package main

import (
	"bytes"
	"fmt"
	"io"
	"log"
	"net"
	"os"
	"strconv"
	"time"

	"github.com/hashicorp/memberlist"
)

var (
	datagram = []byte("memberlist UDP payload")
	stream   = bytes.Repeat([]byte("memberlist TCP payload"), 400)
)

type delegate struct {
	messages chan []byte
}

func (d delegate) NodeMeta(int) []byte                                        { return nil }
func (d delegate) GetBroadcasts(int, int) [][]byte                            { return nil }
func (d delegate) LocalState(bool) []byte                                     { return []byte("go-state") }
func (d delegate) MergeRemoteState([]byte, bool)                              {}
func (d delegate) AckPayload() []byte                                         { return []byte("go-ack") }
func (d delegate) NotifyPingComplete(*memberlist.Node, time.Duration, []byte) {}
func (d delegate) NotifyMsg(msg []byte) {
	select {
	case d.messages <- bytes.Clone(msg):
	default:
	}
}

func runServer(list *memberlist.Memberlist, events <-chan []byte) {
	fmt.Println(list.LocalNode().Address())
	timeout := time.After(8 * time.Second)
	var udp, tcp bool
	for !udp || !tcp {
		select {
		case event := <-events:
			udp = udp || bytes.Equal(event, datagram)
			tcp = tcp || bytes.Equal(event, stream)
		case <-timeout:
			log.Fatal("Go server did not receive both application messages")
		}
	}

	for until := time.Now().Add(3 * time.Second); time.Now().Before(until); {
		if list.NumMembers() == 1 {
			fmt.Println("OK")
			return
		}
		time.Sleep(10 * time.Millisecond)
	}
	log.Fatal("Go server did not observe the C++ peer leaving")
}

func runClient(list *memberlist.Memberlist, seed string) {
	count, err := list.Join([]string{seed})
	if count != 1 || err != nil {
		log.Fatalf("Go join: %d: %v", count, err)
	}
	var peer *memberlist.Node
	for _, node := range list.Members() {
		if node.Name == "server" {
			peer = node
		}
	}
	if peer == nil {
		log.Fatal("C++ node missing from Go membership")
	}
	if _, err := list.Ping(peer.Name, &net.UDPAddr{IP: peer.Addr, Port: int(peer.Port)}); err != nil {
		log.Fatalf("Go ping: %v", err)
	}
	if err := list.SendBestEffort(peer, datagram); err != nil {
		log.Fatal(err)
	}
	if err := list.SendReliable(peer, stream); err != nil {
		log.Fatal(err)
	}
	if err := list.Leave(3 * time.Second); err != nil {
		log.Fatal(err)
	}
	fmt.Println("OK")
}

func main() {
	if len(os.Args) < 4 {
		log.Fatal("usage: go-peer server|client protocol plain|encrypted [seed]")
	}
	role := os.Args[1]
	version, err := strconv.Atoi(os.Args[2])
	if err != nil || version < 1 || version > 5 {
		log.Fatal("invalid protocol version")
	}
	d := delegate{messages: make(chan []byte, 16)}
	conf := memberlist.DefaultLocalConfig()
	conf.Name = role
	conf.BindAddr = "127.0.0.1"
	conf.BindPort = 0
	conf.Label = "memberlist-interop"
	conf.ProtocolVersion = uint8(version)
	conf.Delegate = d
	conf.Ping = d
	conf.LogOutput = io.Discard
	if os.Args[3] == "encrypted" {
		conf.SecretKey = bytes.Repeat([]byte{0x71}, 32)
	}
	list, err := memberlist.Create(conf)
	if err != nil {
		log.Fatal(err)
	}
	defer list.Shutdown()
	if role == "server" {
		runServer(list, d.messages)
	} else if role == "client" && len(os.Args) == 5 {
		runClient(list, os.Args[4])
	} else {
		log.Fatal("invalid peer role or seed")
	}
}
