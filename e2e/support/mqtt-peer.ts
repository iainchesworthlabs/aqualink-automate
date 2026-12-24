import { connect, type Socket } from 'node:net';
import { generate, parser, type Packet } from 'mqtt-packet';

/**
 * A minimal MQTT 3.1.1 client for the MQTT specs: it plays the part of Home Assistant, which
 * reads the retained topics and publishes plain-text commands. QoS 0 only.
 */
export class MqttPeer {
  private readonly latest = new Map<string, string>();

  private constructor(private readonly socket: Socket) {}

  static async connect(port: number, topicFilter: string): Promise<MqttPeer> {
    const socket = connect(port, '127.0.0.1');
    const peer = new MqttPeer(socket);
    const packets = parser({ protocolVersion: 4 });

    const subscribed = new Promise<void>((resolve, reject) => {
      socket.once('error', reject);
      packets.on('error', reject);
      packets.on('packet', (packet: Packet) => {
        if (packet.cmd === 'connack') {
          socket.write(generate({ cmd: 'subscribe', messageId: 1, subscriptions: [{ topic: topicFilter, qos: 0 }] }));
        } else if (packet.cmd === 'suback') {
          resolve();
        } else if (packet.cmd === 'publish') {
          peer.latest.set(packet.topic, packet.payload.toString());
        }
      });
    });
    socket.on('data', (chunk) => packets.parse(chunk));

    socket.write(
      generate({ cmd: 'connect', protocolId: 'MQTT', protocolVersion: 4, clean: true, clientId: 'e2e-peer', keepalive: 0 }),
    );
    await subscribed;
    return peer;
  }

  /** The most recent payload seen on a topic, or undefined. */
  last(topic: string): string | undefined {
    return this.latest.get(topic);
  }

  publish(topic: string, payload: string): void {
    this.socket.write(generate({ cmd: 'publish', topic, payload, qos: 0, dup: false, retain: false }));
  }

  close(): void {
    this.socket.destroy();
  }
}
