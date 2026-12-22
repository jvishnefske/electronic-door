#include "superserial.h"
//#define DEBUG1


SuperSerial::SuperSerial (rs485* b, byte addr) {
  LOG_DUMP(F("SuperSerial::SuperSerial()\r\n"));
  this->bus = b;
  this->deviceAddress = addr;
  this->newMessage = false;
  this->dataQueued = false;
  this->debugPort = nullptr;
  this->responsePacket.SetDestAddr(ADDR_MASTER);
  this->responsePacket.SetSrcAddr(this->deviceAddress);
  this->currentTransaction = 0;
  this->retryCount = 0;
  this->lastPacketSend = 0;

  //TODO: make this configurable
  this->retryTimeout = 100;
  this->maxRetries = 3;
}

void SuperSerial::SetDebugPort(SoftwareSerial* port)  {
  LOG_DUMP(F("SuperSerial::SetDebugPort()\r\n"));
  debugPort = port;
  queuedPacket.SetDebugPort(debugPort);
  receivedPacket.SetDebugPort(debugPort);
  responsePacket.SetDebugPort(debugPort);
}

void SuperSerial::SetAddress(byte addr)  {
  this->deviceAddress = addr;
  this->responsePacket.SetSrcAddr(this->deviceAddress);
}

bool SuperSerial::NewMessage()  {
  LOG_DUMP(F("SuperSerial::NewMessage()\r\n"));
  return newMessage;
}

bool SuperSerial::DataQueued()  {
  LOG_DUMP(F("SuperSerial::DataQueued()\r\n"));
  return this->dataQueued;
}

void SuperSerial::Update()  {
  LOG_DUMP(F("SuperSerial::Update()\r\n"));
  this->GetPacket();
  if (this->dataQueued && millis() - this->lastPacketSend > this->retryTimeout)  {
    LOG_DEBUG(F("Current transaction: "));
    LOG_DEBUG(currentTransaction);
    LOG_DEBUG(F("\r\n"));
    if (this->retryCount < this->maxRetries)  {
      LOG_DEBUG(F("Timed out waiting for response: resending last packet\r\n"));
      this->retryCount++;
      this->SendPacket(&queuedPacket);
    }
    else  {
      LOG_ERROR(F("Failed to receive response after max retries\r\n"));
      this->retryCount = 0;
      this->dataQueued = false;
    }
  }
}

Message SuperSerial::GetMessage()  {
  LOG_DUMP(F("SuperSerial::GetMessage()\r\n"));
  this->newMessage = false;
  return this->receivedPacket.Msg();
}


bool SuperSerial::GetPacket() {
  LOG_DUMP(F("SuperSerial::GetPacket()\r\n"));
  for (int i = this->bus->Available(); i > 0; i--)  {
    byte byteReceived = this->bus->Receive();    // Read received byte
    switch (this->decoder.Push(byteReceived, &this->receivedPacket))  {
      case FRAME_OK:
        if (this->HandlePacket())  {
          return true;
        }
        break;
      case FRAME_DISCARDED:
        LOG_DEBUG(F("Start byte inside a frame; discarding partial frame\r\n"));
        break;
      case FRAME_TOO_SHORT:
        LOG_DEBUG(F("Packet too short, discarding\r\n"));
        break;
      case FRAME_BAD_LENGTH:
        LOG_ERROR(F("Received Packet of incorrect length\r\n"));
        break;
      case FRAME_BAD_CRC:
        LOG_ERROR(F("CRC does not match\r\n"));
        break;
      case FRAME_OVERFLOW:
        LOG_ERROR(F("Serial receive buffer overflow!\r\n"));
        break;
      case FRAME_PENDING:
      default:
        break;
    }
  }
  return false;
}

// Applies addressing and transaction rules to a valid frame in receivedPacket.
// Returns true when it carries a new message for the application.
bool SuperSerial::HandlePacket()  {
  if (this->receivedPacket.DestAddr() != this->deviceAddress &&
      this->receivedPacket.DestAddr() != ADDR_BROADCAST)  {
    //Ignore packets not sent to this device's address
    LOG_DEBUG(F("Ignoring packet sent to different address\r\n"));
    return false;
  }
  LOG_INFO(F("Got valid packet\r\n"));
  if (this->receivedPacket.DestAddr() == ADDR_BROADCAST)  {
    LOG_DEBUG(F("Received Broadcast packet\r\n"));
    this->newMessage = true;
    return true;
  }
  if (this->receivedPacket.TransID() == this->currentTransaction)  {
    if (this->receivedPacket.Func() == F_ACK)  {
      LOG_DEBUG(F("Received ACK\r\n"));
      this->dataQueued = false;
      this->retryCount = 0;
    }
    else  {
      LOG_DEBUG(F("Received duplicate packet. Sending ACK and ignoring.\r\n"));
      SendACK(this->receivedPacket.TransID());
    }
    return false;
  }
  if (this->receivedPacket.Func() == F_ACK)  {
    LOG_ERROR(F("Received ack for non-current transaction\r\n"));
    return false;
  }
  LOG_DEBUG(F("Sending ACK.\r\n"));
  this->currentTransaction = this->receivedPacket.TransID();
  SendACK(this->receivedPacket.TransID());
  this->newMessage = true;
  return true;
}

void SuperSerial::QueueMessage(byte function, const byte* payload, byte length)  {
  LOG_DUMP(F("SuperSerial::QueueMessage()\r\n"));
  LOG_INFO(F("Update Queued\r\n"));
  //TODO: Currently only supports queueing one message
  if (!this->queuedPacket.SetMsg(function, payload, length))  {
    LOG_ERROR(F("Payload too long; message not queued\r\n"));
    return;
  }
  this->queuedPacket.SetDestAddr(ADDR_MASTER);
  this->queuedPacket.SetSrcAddr(this->deviceAddress);
  this->SendPacket(&queuedPacket);
}

void SuperSerial::SendPacket(Packet* p)  {
  LOG_DUMP(F("SuperSerial::SendPacket()\r\n"));

  if (!this->dataQueued)  {
    currentTransaction = (currentTransaction + 1) % 255;
    this->dataQueued = true;
  }
  p->SetTransID(currentTransaction);
  // ComputeCRC used to write two bytes past a stack VLA (the old "sometimes
  // program crashes here" bug); it now uses a fixed MAX_PACKET_SIZE buffer.
  p->SetCRC(p->ComputeCRC());
  byte array[MAX_ESCAPED_SIZE];
  byte length = p->ToEscapedArray(array);

  bus->Send(array, length);
  this->lastPacketSend = millis();
}

inline void SuperSerial::SendControl(byte function, byte transID)  {
  LOG_DUMP(F("SuperSerial::SendACK()\r\n"));
  responsePacket.SetMsg(function, NULL, 0);
  responsePacket.SetTransID(transID);
  responsePacket.SetCRC(responsePacket.ComputeCRC());

  byte array[MAX_ESCAPED_SIZE];
  byte length = responsePacket.ToEscapedArray(array);
  bus->Send(array, length);
}

inline void SuperSerial::SendACK(byte transID)  {
  LOG_DUMP(F("SuperSerial::SendACK()\r\n"));
  return SendControl(F_ACK, transID);
}
