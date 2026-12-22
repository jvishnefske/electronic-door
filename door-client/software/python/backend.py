#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

backend.py - contains code for accessing/modifying the database

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''
#@TODO: Make proper use of transactions
#	Note: transaction is started when the cursor is created, ended by db.commit|rollback
#@TODO: Add debug logging

import os
import MySQLdb, MySQLdb.cursors
from passlib.hash import sha512_crypt

USER_LOOKUP_QUERIES = {
	'id': '''SELECT * FROM users JOIN rfids ON users.userID = rfids.userID WHERE rfids.id = %s''',
	'email': '''SELECT * FROM users WHERE email = %s''',
	'userID': '''SELECT * FROM users WHERE userID = %s''',
}
USER_TAGS_QUERY = '''
	SELECT tags.* FROM tags
		JOIN userTags ON tags.tagID = userTags.tagID
		JOIN users ON userTags.userID = users.userID
	WHERE users.userID = %s
	'''
USER_KEYS_QUERY = '''SELECT * from rfids WHERE userID = %s'''
SHOW_COLUMN_QUERIES = {
	'users': '''SHOW COLUMNS FROM users WHERE Field = %s''',
	'logs': '''SHOW COLUMNS FROM logs WHERE Field = %s''',
}
DELETE_USER_ROWS_QUERIES = {
	'logs': '''DELETE FROM logs WHERE userID = %s''',
	'rfids': '''DELETE FROM rfids WHERE userID = %s''',
	'userTags': '''DELETE FROM userTags WHERE userID = %s''',
	'users': '''DELETE FROM users WHERE userID = %s''',
}

class MySQLBackend(object):
	def __init__(self, host, db, user, passwd):
		'''
		Initiate a connection to the database using constructor arguments,
		and store these credentials for subsequent reconnects

		Args:
		  host (string): hostname of database computer
		  db (string): name of MySQL computer
		  user (string): MySQL username
		  passwd (string): MySQL password
		'''
		self.dbInfo = {'host':host, 'db':db, 'user':user, 'passwd':passwd}
		self.db = MySQLdb.connect(
			host=host, db=db,
			user=user, passwd=passwd,
			cursorclass=MySQLdb.cursors.DictCursor
		)

	def reconnectDB(self):
		'''
		Re-connect to database using stored credentials
		'''
		self.db.close()
		self.db = MySQLdb.connect(
			host=self.dbInfo['host'], db=self.dbInfo['db'],
			user=self.dbInfo['user'], passwd=self.dbInfo['passwd'],
			cursorclass=MySQLdb.cursors.DictCursor
		)
	
	#@TEST added this to make sure data is up-to-date. Not sure if it's the best way
	#only useful if long running scripts like door-lock.py
	def ensureConnection(self):
		if self.db.stat() == "MySQL server has gone away":
			self.reconnectDB()
		self.db.commit()				

	#@TODO: Unit tests
	def log(self, logType, rfid=None, userID=None, message=None, commit=True):
		'''
		Write a log to MySQL database
		
		Args:
		  logtype (string): 'assign', 'activate', 'de-activate', 'unlock', 'deny', 'message', 'error'
		  rfid (string, optional): id number of rfid card, Default=None
		  userID (string, optional): the user's ID number, Default=None
		  message (string, optional): additional information, Default=None
		  commit (bool, optional): if True commit the transaction, Default=True
		'''
		sql = '''
			INSERT INTO logs
				(timestamp, logType, rfid, userID, message)
			VALUES
				(UNIX_TIMESTAMP(), %s, %s, %s, %s)'''
		if logType not in self.getValidLogTypes():
			raise ValueError
		cursor = self.db.cursor()
		cursor.execute(sql, (logType, rfid, userID, message))
		cursor.close()
		if commit:
			self.db.commit()

	def getLogs(self, filters=None):
		'''
		Retrieve log entries, optionally filtered.

		Args:
		  filters (dict, optional): column name -> value, comma-separated values, or list of values

		Returns:
		  [0, rows] on success, [1, None] if a filter names an unknown column, None on a database error
		'''
		columns = self.getColumnNames('logs')
		conditions = []
		params = []
		for column, wanted in (filters or {}).items():
			if column not in columns:
				return [1, None]
			values = wanted.split(',') if isinstance(wanted, str) else list(wanted)
			# the column name is one the database itself reported for the logs table
			conditions.append('`' + column + '` IN (' + ','.join(['%s'] * len(values)) + ')')
			params.extend(values)
		sql = "SELECT * FROM logs"
		if conditions:
			sql += " WHERE " + " AND ".join(conditions)
		cursor = self.db.cursor()
		try:
			cursor.execute(sql, params)
			data = cursor.fetchall()
		except MySQLdb.OperationalError:
			return None
		finally:
			cursor.close()

		return [0, data]

	def getValidTags(self):
		'''
		Retrieve a list of tag names configured in the database.

		Returns:
		  a list of tag names
		'''
		sql = 	'''
			SELECT tag FROM tags
			'''

		cursor = self.db.cursor()
		cursor.execute(sql)
		data = [tag['tag'] for tag in cursor.fetchall()]
		cursor.close()
		self.db.commit()
		return data

	def getColumnNames(self, table):
		'''
		Retrieve a list of column names from a table in the database.

		Args:
		  table (string): the name of the table

		Returns:
		  a list of the names of the columns in the table
		'''
		sql = 	'''
			SELECT column_name
			FROM information_schema.columns
			WHERE table_schema='MakeICTMemberKeys'
			AND table_name=%s
			'''
		cursor = self.db.cursor()
		cursor.execute(sql, (table,))
		data = [column['column_name'] for column in cursor.fetchall()]
		cursor.close()
		self.db.commit()
		return data
		

	def getValidStatuses(self):
		'''
		Retrieve a list of possible statuses configured in the database.

		Returns:
		  list of possible statuses
		'''
		return self.getEnumValues('users', 'status')

	def getValidLogTypes(self):
		'''
		Retrieve list of log types configured in the database.

		Returns:
		  list of log types
		'''
		return self.getEnumValues('logs', 'logType')	

	def getEnumValues(self, table, field):
		'''
		Retrieve a list of valid values for an enum in the database.

		Args:
		  table (string): the name of the table to access
		  field (string): the name of the field containing the enum

		Returns:
		  a list of names defined in the enum
		'''
		sql = SHOW_COLUMN_QUERIES[table]

		cursor = self.db.cursor()
		cursor.execute(sql, (field,))
		data = [datum[1:-1] for datum in cursor.fetchone()['Type'][5:-1].split(',')]
		cursor.close()
		self.db.commit()
		return data
		

	def saltAndHash(self, data):
		'''
		Salt and hash a plaintext password using SHA512 algorithm

		Args:
		  data (string): a plaintext password
		Returns:
		  A string containing the salted hash of the password
		'''
		return sha512_crypt.hash(data)
	
	def getUser(self, key, value):
		'''
		Retrieve information about a user whose attribute %key is %value
		
		Args:
		  key (string): 'email' or 'userID' or 'id'
		  value (string): the user's e-mail address, userID, or NFC key UID
		Returns:
		  Dict of user data if the user exists
		  None if the user does not exist
		'''
		self.ensureConnection()
		if key not in USER_LOOKUP_QUERIES:
			#@TODO: not a valid key, raise an exception?
			return None
		cursor = self.db.cursor()
		cursor.execute(USER_LOOKUP_QUERIES[key], (value,))
		user = cursor.fetchone()
		if user is not None:
			self._add_tags_and_keys(cursor, user)
		cursor.close()
		self.db.commit()
		return user

	def _add_tags_and_keys(self, cursor, user):
		cursor.execute(USER_TAGS_QUERY, (user['userID'],))
		user['tags'] = [tag['tag'] for tag in cursor.fetchall()]
		cursor.execute(USER_KEYS_QUERY, (user['userID'],))
		user['rfids'] = [key['id'] for key in cursor.fetchall()]

	def getUserByEmail(self, email):
		'''
		Retrieve information for user with a given e-mail
		
		Args:
		  email (string): the e-mail address of the user
		Returns:
		  Dict of user data if the user exists
		  None if the user does not exist
		'''
		return self.getUser('email', email)

	def getUserByUserID(self, userID):
		'''
		Retrieve information for user with a given userID
		
		Args:
		  userID (string): the userID of the user
		Returns:
		  Dict of user data if the user exists
		  None if the user does not exist
		'''
		return self.getUser('userID', userID)

	def getUserByKeyID(self, key):
		'''
		Look up user given a card id number
		
		Args:
		  key (string): the UID of an NFC key
		Returns:
		  Dict of user data if the user exists
		  None if card is not registered to a user
		'''
		return self.getUser('id', key)

	def getAllUsers(self):
		'''
		Get all users in the database.

		Returns:
		  List of dicts containing user information
		'''
		cursor = self.db.cursor()
		cursor.execute('''SELECT * FROM users''')
		user_list = cursor.fetchall()
		for user in user_list:
			self._add_tags_and_keys(cursor, user)
		cursor.close()
		self.db.commit()
		return user_list
	
	def updateUser(self, userID, email=None, firstName=None, lastName=None, tags=None, status=None, password=None):
		'''
		Update an existing user

		Args:
		  userID (string): the userID of the user to be edited
		  email (string, optional): updated e-mail address
		  firstName (string, optional): updated first name
		  lastName (string, optional): updated last name
		  tags (list of strings, optional): updated list of tags
		  password (string, optional): updated password
		'''
		changes = [('email', email), ('firstName', firstName), ('lastName', lastName), ('status', status)]
		assignments = [(column, value) for column, value in changes if value is not None]
		if password == '':
			assignments.append(('passwordHash', None))	# remove the stored password
		elif password is not None:
			assignments.append(('passwordHash', self.saltAndHash(password)))

		cursor = self.db.cursor()
		if assignments:
			# column names come from the fixed list above; every value is a query parameter
			sql = 'UPDATE users SET ' + ', '.join(column + '=%s' for column, _ in assignments) + ' WHERE userID = %s'
			cursor.execute(sql, [value for _, value in assignments] + [userID])
		
		if tags is not None:
			cursor.execute('''DELETE FROM userTags WHERE userID = %s''', (userID,))
			if tags != '':
				for tag in tags:
					cursor.execute('''INSERT INTO userTags (userID, tagID)
							  VALUES(
							  (SELECT userID FROM users WHERE userID = %s),
						 	 (SELECT tagID FROM tags WHERE tag = %s))''', 
						 	 (userID, tag))
	
		cursor.close()
		self.db.commit()

	def addUser(self, email, firstName=None, lastName=None, password=None, tags=None):
		'''
		Add a user to the database

		Args:
		  email (string): user's e-mail address
		  firstname (string, optional): user's first name, default=None
		  lastName (string, optional): user's last name, default=None
		  password (string, optional): user's password, default=None
		Returns:
		  A string containing the newly created user's ID number
		'''
		sql = 	'''
			INSERT INTO users
				(email, firstName, lastName, passwordHash)
			VALUES
				(%s, %s, %s, %s)
			'''
		sql2 = 	'''
			INSERT INTO userTags (userID, tagID)
			VALUES (%s,(SELECT tagID FROM tags WHERE tag = %s))
			'''

		if not password:
			password = None
		else:
			password = self.saltAndHash(password)
		cursor = self.db.cursor()
		cursor.execute(sql, (email, firstName, lastName, password))
		user = self.getUserByUserID(cursor.lastrowid)
		if tags is not None:
			for tag in tags:
				cursor.execute(sql2, (user['userID'], tag))
		cursor.close()
		self.db.commit()
		if user is not None:
			return user['userID']
		return None
	
	#@TEST: added for testing.
	def rmUser(self, userID):
		'''
		Delete a user with a given userID.

		Args:
		  userID (string): Unique ID of user to delete
		'''
		cursor = self.db.cursor()
		for table in ('logs', 'rfids', 'userTags', 'users'):
			cursor.execute(DELETE_USER_ROWS_QUERIES[table], (userID,))
		cursor.close()

		self.db.commit()
	
	#@TODO: Unit tests
	def enroll(self, key, userID, autoSteal=False):
		'''
		Link an rfid card serial number to a user

		Args:
		  key (string): the rfid serial number
		  userID (string): the user's ID number
		  autoSteal (bool, optional): if True assign the key even if it is already assigned
		'''
		sql = '''
			INSERT INTO rfids
				(id, userID)
			VALUES (%(key)s, %(userID)s)'''
		if autoSteal:
			sql = sql + ' ON DUPLICATE KEY UPDATE userID=%(userID)s'
		
		cursor = self.db.cursor()
		cursor.execute(sql, {'key': key, 'userID': userID })
		self.log('assign', key, userID, commit=False)

		sql = 'UPDATE users SET status=\'active\' WHERE userID=%(userID)s'
		cursor.execute(sql, { 'userID': userID })
		self.log('activate', userID=userID, commit=False)
		cursor.close()
		
		self.db.commit()

	def unenroll(self, userID, keyUID):
		'''
		Remove NFC key from user

		Args:
		  userID (string): unique ID of the user
		  keyUID (string): UID of the card
		'''
		sql = 	'''
			DELETE FROM rfids WHERE id = %s AND userID = %s
			'''
		cursor = self.db.cursor()
		cursor.execute(sql,(keyUID, userID))
		cursor.close()
		self.db.commit()

CREDENTIALS_FILE = os.environ.get('DOOR_DB_CREDENTIALS', '/home/pi/code/makeictelectronicdoor/web/include/DB_CREDENTIALS')
with open(CREDENTIALS_FILE, 'r') as credentialsFile:
	credentials = credentialsFile.read().strip().split("\t")

try:
	backend = MySQLBackend(
		host="localhost", db="MakeICTMemberKeys",
		user=credentials[0], passwd=credentials[1])
except Exception:
	print("Failed to log in to the database as %s" % credentials[0])
	raise
