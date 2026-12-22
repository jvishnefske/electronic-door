#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

edit_user.py: Add/Edit user info in MakeICT database

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''

import argparse
from backend import backend
from get_user import getUser
from cli_helper import putMessage, getInput, validateEmail, severity

validTags = backend.getValidTags()
validStatuses = backend.getValidStatuses()

def current_value(user, field):
	return user[field] if user else ''

def prompt_email(user, mode):
	while True:
		email = getInput("e-mail", current_value(user, 'email'))
		if email is None and mode == 'edit':
			return None
		if email == '-':
			message = "Not a valid e-mail address" if mode == 'add' else "Cannot delete e-mail; edit instead."
			putMessage(message, level=severity.ERROR)
		elif not validateEmail(email):
			putMessage("Not a valid e-mail address", level=severity.ERROR)
		elif backend.getUserByEmail(email):
			putMessage("e-mail address is already in use!", level=severity.ERROR)
		else:
			return email

def prompt_name(label, user, field, mode):
	while True:
		name = getInput(label, current_value(user, field))
		if name is not None or mode == 'edit':
			return name
		putMessage("This field is required", level=severity.ERROR)

def prompt_status(user):
	while True:
		status = getInput("Status", current_value(user, 'status'))
		if status is None:
			return None
		if status == '-':
			putMessage("Cannot delete status; edit instead.", level=severity.ERROR)
		elif status not in validStatuses:
			putMessage("Invalid status '{:s}'".format(status), level=severity.ERROR)
		else:
			return status

def prompt_tags(user):
	'''
	Returns the new list of tags, '' to delete every tag, or None to leave them unchanged.
	'''
	while True:
		putMessage("Enter '-' to delete stored tags.")
		user_input = getInput("Tags", ", ".join(user['tags']) if user else '')
		if user_input is None or user_input == '-':
			return '' if user_input == '-' else None
		tags = [x.strip() for x in user_input.split(',') if x != '']
		invalid = [tag for tag in tags if tag not in validTags]
		for tag in invalid:
			putMessage("Invalid tag '{:s}'".format(tag), level=severity.ERROR)
		if tags and not invalid:
			return tags

def prompt_password():
	putMessage("Enter '-' to delete stored password.")
	password = getInput("Password", password=True)
	if not password:
		return password
	confirm_password = getInput("Confirm password", password=True)
	while password != confirm_password:
		putMessage("Passwords do not match", level=severity.ERROR)
		password = getInput("Password", password=True)
		confirm_password = getInput("Confirm password", password=True)
	return password

def find_user_to_edit(user_id, email):
	if user_id or email:
		return getUser(user_id if user_id else email, confirm=False)
	return None

def editUser(userID=None, email=None, firstName=None, lastName=None, status=None, tags=None, password=None):
	user = find_user_to_edit(userID, email)
	if user:
		putMessage("Editing user [{:d}] '{:s} {:s}'".format(
			user['userID'], user['firstName'], user['lastName']), level=severity.WARNING)
		putMessage("Enter new information to change.")
		putMessage("Leave blank to leave stored info unchanged.")
		mode = 'edit'
	elif email or not userID:
		putMessage("Adding new user")
		mode = 'add'
	else:
		return None
	if email is None:
		email = prompt_email(user, mode)
	if firstName is None:
		firstName = prompt_name("First Name", user, 'firstName', mode)
	if lastName is None:
		lastName = prompt_name("Last  Name", user, 'lastName', mode)
	if status is None:
		status = prompt_status(user)
	if tags is None:
		tags = prompt_tags(user)
	if not password:
		password = prompt_password()
	if password == '-':
		password = ''
	if password == '':
		putMessage("Password will be removed!", level=severity.WARNING)
	
	if mode == 'add':
		userID = backend.addUser(email, firstName, lastName, password, tags)
		if userID is None:
			putMessage("Failed to add user", level=severity.ERROR)
			return 1
		putMessage("User [{:d}] added to the database".format(userID), level=severity.OK)
		return 0
	backend.updateUser(user['userID'], email=email, firstName=firstName,
			   lastName=lastName, status=status, tags=tags, password=password)
	putMessage("Information for user [{:d}] has been updated".format(user['userID']),
		   level=severity.OK)
	return 0

if __name__ == "__main__":
	parser = argparse.ArgumentParser(description='Add a user to the MakeICT database.')
	parser.add_argument("-u", "--userid", help="The user's userID.")
	parser.add_argument("-e", "--email", help="The user's e-mail address.")
	parser.add_argument("-f", "--firstname", help="The user's first name.")
	parser.add_argument("-l", "--lastname", help="The user's last name.")
	parser.add_argument("-p", "--password", help="The user's password.")
	parser.add_argument("-s", "--status", help="The user's status.", choices=validStatuses)
	parser.add_argument("-t", "--tags", choices=validTags, nargs='+')
	args = parser.parse_args()

	try:
		editUser(args.userid, args.email, args.firstname, args.lastname, args.status, args.tags, args.password)
	except KeyboardInterrupt:
		pass
