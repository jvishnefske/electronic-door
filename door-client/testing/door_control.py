#!/usr/bin/python3
'''
Bench-test driver for a door client on the RS-485 bus (legacy 0x7E-framed protocol).
'''

import time
import serial
from CRC16 import CRC16

# receive_packet's result when no serial port is open
NO_PORT = None


class DoorControl:
    import RPi.GPIO as GPIO

    GPIO.setmode(GPIO.BCM)

    rw_pin = 18
    GPIO.setup(rw_pin, GPIO.OUT)
    GPIO.output(rw_pin, GPIO.LOW)
    
    checker = CRC16(modbus_flag = True)

    b_flag = 0x7E
    b_esc = 0x7D
    ACK_wait = False
    escaping = False
    client_address = 0x01
    trans_ID = 0x10
    ser = serial.Serial('/dev/ttyAMA0', 9600)
    
    def __init__(self):
        self.set_driver('input')

    def set_port(self, port):
        self.ser = serial.Serial(port, 9600)

    def check_CRC(self, packet):
        '''True if the packet's last two bytes (high byte first) are the Modbus CRC of the rest.'''
        if len(packet) < 3:
            return False
        expected = self.compute_CRC(packet, len(packet) - 2)
        return expected == (packet[-2] << 8) + packet[-1]

    def set_address(self, addr):
        self.client_address = addr

    def display_packet(self, packet):
        length = len(packet)
        print("========================")
        print(packet)
        print("length:", length)
        if length < 6:
            print("ERROR: Packet too short")
            return
        print("transaction ID:", hex(packet[0]))
        print("from:", hex(packet[1]))
        print("to:", hex(packet[2]))
        print("------------------------")
        print("function:", packet[3])
        print("data:", packet[4:-2])
        print("------------------------")
        print("CRC:", hex(packet[-2]), hex(packet[-1]))
        print("Calculated CRC:", self.compute_CRC(packet, length - 2))
        if not self.check_CRC(packet):
            print("ERROR: CRC incorrect")

    def process_packet(self, packet):
        print(packet)
        if len(packet) > 3 and packet[3] < 0x0A:
            print(packet[3])

    def compute_CRC(self, data, length):
        crc = 0xFFFF
        for byte in data[:length]:
            crc ^= byte
            for _ in range(8):
                if crc & 0x0001:
                    crc = (crc >> 1) ^ 0xA001
                else:
                    crc >>= 1
        return crc

    def set_driver(self, mode):
        if mode == 'output':
            self.GPIO.output(self.rw_pin, self.GPIO.LOW)
            time.sleep(0.01)
        elif mode == 'input':
            time.sleep(0.02)
            self.GPIO.output(self.rw_pin, self.GPIO.HIGH)

    def escape(self, payload):
        escaped = bytearray()
        for byte in payload:
            if byte in (self.b_flag, self.b_esc):
                escaped.append(self.b_esc)
            escaped.append(byte)
        return escaped

    def send_packet(self, from_addr=0x00, to_addr=None, function=0x00, payload=None):
        '''Sends one frame; returns 0 when written, 1 if no serial port is open.'''
        payload = payload or []
        if to_addr is None:
            to_addr = self.client_address
        packet = (bytes([self.b_flag, self.trans_ID, from_addr, to_addr, function, len(payload)])
                  + self.escape(payload) + bytes([0xFF, 0xFF, self.b_flag]))
        self.set_driver('output')
        try:
            self.ser.write(packet)
        except AttributeError:
            return 1
        finally:
            self.set_driver('input')
        return 0

    def get_update(self):
        self.send_packet(function=0x0A)

    def receive_packet(self, packet):
        '''
        Reads one byte into packet. Returns True once a whole packet has arrived, False while it is
        still arriving, and NO_PORT if no serial port is open.
        '''
        try:
            byte = self.ser.read()[0]
        except AttributeError:
            return NO_PORT
        if byte == self.b_esc and not self.escaping:
            self.escaping = True
            return False
        if byte == self.b_flag and not self.escaping:
            return bool(packet)
        packet.append(byte)
        print("received:", byte)
        self.escaping = False
        return False

    def CRC16(self, output):
        '''Returns output (bytes) followed by its Modbus CRC, low byte first.'''
        data = bytes(output)
        crc = 0xFFFF
        for byte in data:
            crc ^= byte
            for _ in range(8):
                mask = 0xA001 if crc & 0x1 else 0x00
                crc = ((crc >> 1) & 0x7FFF) ^ mask
        return data + bytes([crc % 256, crc // 256])


if __name__ == '__main__':
    test = DoorControl()
    print(test.CRC16(b'1234'))
