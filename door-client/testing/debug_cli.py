#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

debug_cli.py: ClI interface for debugging and testing door hardware

Authors:
        Dominic Canare <dom@greenlightgo.org>
        Rye Kennedy <ryekennedy@gmail.com>
        Christian Kindel <iceman81292@gmail.com>
'''

from cmd import Cmd
from cli_helper import putMessage, severity
import door_control

import os, subprocess, readline, sys

Dir = os.path.realpath(os.path.dirname(__file__))

historyFile = os.path.join(Dir, '.cli-history')

control = door_control.DoorControl()

# name: (tones, durations)
TUNES = {
    'scale': ([48, 50, 52, 53, 55, 57, 59, 60], [21, 21, 21, 21, 21, 21, 21, 12]),
    'fanfare': ([34, 34, 32, 34, 38, 40, 38, 40, 43], [21, 7, 7, 7, 21, 7, 7, 7, 42]),
    'birthday': ([54, 54, 56, 54, 59, 58, 0, 54, 54, 56, 54, 61, 59, 0, 54, 54, 66, 63, 59, 58, 56, 0, 64, 64, 63, 59, 61, 59],
                 [14, 6, 20, 20, 20, 20, 20, 14, 6, 20, 20, 20, 20, 20, 14, 6, 20, 20, 20, 20, 40, 10, 14, 6, 20, 20, 23, 17]),
}


class DebugCLI(Cmd):
    def __init__(self,completekey='tab', stdin=None, stdout=None):
        Cmd.__init__(self,completekey, stdin, stdout)
        self.prompt = "\001\033[1m\033[34m\002DEBUG_CMD>\001\033[0m\002 "
        try:
            readline.read_history_file(historyFile)
        except IOError:
            open(historyFile, 'a').close()
            readline.read_history_file(historyFile)

    def emptyline(self):
        # An empty line does nothing (Cmd's default would repeat the last command).
        return False
   
    def do_port(self, args):
        control.set_port("/dev/tty" + args)
    
    def complete_port(self, text, line, start_index, end_index):
        ports = [port[8:] for port in ['/dev/ttyUSB0', '/dev/ttyUSB1']]
        if text:
            return [port for port in ports
                if port.startswith(text)]
        else:
            return ports
        

    def do_display(self, args):
        try:
            packet = []
            while 1:
                print("get update")
                control.get_update()
                while 1:
                    if control.receive_packet(packet):
                        control.process_packet(packet)
                        del packet[:]
                        break
        except KeyboardInterrupt:
            pass

    def do_unlock(self, args):
        if args:
            duration = int(args)
        else:
            duration = 0
        control.send_packet(function = 1, payload = [duration])

    def do_lock(self, args):
        control.send_packet(function = 2)
 
    def do_play(self, args):
        if args not in TUNES:
            putMessage("Unknown tune: " + args, '', severity.ERROR)
            return
        tones, durations = TUNES[args]
        if control.send_packet(function=0x05, payload=tones + durations) == 1:
            putMessage("Serial Port not set!", '', severity.ERROR)
            return
        self.wait_for_acknowledgement()

    def wait_for_acknowledgement(self):
        packet = []
        while True:
            complete = control.receive_packet(packet)
            if complete is door_control.NO_PORT:
                putMessage("Serial Port not set!", '', severity.ERROR)
                return
            if not complete:
                continue
            if len(packet) > 3 and packet[3] in (0xAA, 0xAB):
                if packet[3] == 0xAB:
                    print("ERROR: Packet NAKed")
                return
            del packet[:]

    def complete_play(self, text, line, start_index, end_index):
        tunes = list(TUNES)
        if text:
            return [tune for tune in tunes
                if tune.startswith(text)]
        else:
            return tunes

    def do_light(self, args):
        a = args.split()
        if len(a) != 4:
            putMessage("Usage: light MODE COLOR PERIOD DURATION", '', severity.ERROR)
            return

        mode = int(a[0])
        print(a)
        if a[1] == 'blue':
            color = (0x00, 0x00, 0x40)
        elif a[1] == 'red':
            color = (0x40, 0x00, 0x00)
        elif a[1] == 'green':
            color = (0x00, 0x40, 0x00)
        else:
            color = (0xFF, 0xFF, 0xFF)
        period = int(a[2])
        duration = int(a[3])
        state = [mode, color[0],color[1],color[2], period >> 8, period & 0xFF, duration>>8, duration&0xFF]
        control.send_packet(function=0x08, payload=state)

    def completion(self, text, options):
        return [option for option in options
            if option.startswith(text)]

    def complete_light(self, text, line, start_index, end_index):
        l = line.split()
        l = [line.strip() for line in l if line.strip()]
        options = ["mode ", "color ", "period ", "duration "] 
        
        colors = ["red ", "green ", "blue "]
        if l and l[-1] == "color":
            return colors
        if len(l) > 1 and l[-2] == "color" and line[-1] != ' ':
            return self.completion(l[-1], colors)
        if len(l) <= 1:
            return self.completion(text, options)
        return []

    def do_exit(self, _args):
        readline.write_history_file(historyFile)
        sys.exit(0)

    def help_exit(self):
        print("close DEBUG_CMD")


    def onecmd(self, s):
        try:    
            return Cmd.onecmd(self, s)
        except KeyboardInterrupt:
            # Ctrl+C can leave terminal echo off; turn it back on.
            subprocess.call(['/bin/stty', 'echo'])
            print('\n')

    def cmdloop(self, intro=None):
        try:
            Cmd.cmdloop(self, intro)
        except KeyboardInterrupt:
            print("\nCaught Ctrl+C, exiting")
            self.do_exit('')

