#!/usr/bin/python3
# -*- coding: utf-8 -*-
'''
MakeICT/Bluebird Arthouse Electronic Door Entry

show_user.py: Prints user info for one or more users in a table

Authors:
	Dominic Canare <dom@greenlightgo.org>
	Rye Kennedy <ryekennedy@gmail.com>
	Christian Kindel <iceman81292@gmail.com>
'''
import argparse
import sys
from backend import backend
from prettytable import PrettyTable
from get_user import getUser
from cli_helper import putMessage, parseFilters, severity

FIELD_ORDER = ['userID', 'status', 'email', 'firstName', 'lastName', 'tags', 'rfids']

def as_list(value):
	'''A user field or filter value as a list of strings (numbers are compared as text).'''
	if isinstance(value, int):
		value = str(value)
	return [value] if isinstance(value, str) else value

def matches_filter(user, field, wanted):
	values = as_list(user[field])
	return all(value in values for value in as_list(wanted))

def filter_users(users, filters):
	'''Users matching every filter; raises KeyError for an unknown field.'''
	for field, wanted in filters.items():
		users = [user for user in users if matches_filter(user, field, wanted)]
	return users

def showUser(userID=None, email=None, filters=None, getAll=False):
	user_table = PrettyTable(FIELD_ORDER)
	if getAll or filters:
		try:
			users = filter_users(list(backend.getAllUsers()), filters or {})
		except KeyError:
			return 1
	else:
		search = userID if userID else email
		user = getUser(search, confirm=not search)
		users = [user] if user else []
	for user in users:
		user_table.add_row([user[field] for field in FIELD_ORDER])
	print(user_table)
	return 0

if __name__ == "__main__":
	parser = argparse.ArgumentParser(description='Show a user from the MakeICT database.')
	lookup = parser.add_mutually_exclusive_group()
	lookup.add_argument("-u", "--userid", help="The user's unique userID.")
	lookup.add_argument("-e", "--email", help="The user's email.")
	lookup.add_argument("-a", "--all", help="Show all users in the database", action='store_true')
	#@TODO: incorporate filter syntax into help usage
	parser.add_argument("-f", "--filters", nargs='+', help="Filter results. Syntax - attribute:value1,value2,..")
	args = parser.parse_args()
	if args.filters and not args.all:
		putMessage("warning: Ignoring filters because -a/--all not specified",
				   level=severity.WARNING)
	filterDict = {}
	if args.filters and args.all:
		filterDict = parseFilters(args.filters)
		if filterDict is None:
			sys.exit(1)
	
	try:
		showUser(args.userid, args.email, filterDict, args.all)
	except KeyboardInterrupt:
		pass
