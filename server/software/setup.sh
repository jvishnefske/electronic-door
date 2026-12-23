#!/bin/bash

confirm() {
	local question="$1"
	local response
	read -r -p "$question [Y/n]: " response
	[[ -z "$response" || "$response" == "Y" || "$response" == "y" ]]
}

# Install exactly what the lock file lists, without running any package's lifecycle scripts.
# Only the packages that need a native build are then built, by name.
install_locked_dependencies() {
	npm ci --ignore-scripts
	if [[ $# -gt 0 ]]; then
		npm rebuild "$@"
	fi
}

#########################
# Database configuration
#########################
if confirm "Drop and install database?"; then
	sudo apt-get install postgresql postgresql-contrib
	
	db_name=master_control_program
	db_user=clu
	db_password=$(openssl rand -base64 32)
	admin_email=admin@makeict.org
	admin_password=$(openssl rand -base64 18)
	credentials_file=credentials/DB_CREDENTIALS
	admin_credentials_file=credentials/ADMIN_CREDENTIALS

	sudo su postgres -c "dropdb $db_name"
	sudo su postgres -c "psql -c \"DROP OWNED BY $db_user\"" > /dev/null
	sudo su postgres -c "dropuser $db_user"
	sudo su postgres -c "psql -c \"CREATE USER $db_user WITH PASSWORD '$db_password'\"" > /dev/null
	sudo su postgres -c "createdb -O $db_user $db_name"
	sudo su postgres -c "psql -d $db_name -a < schema.sql" > /dev/null
	# The temporary administrator gets a fresh random password on every install; only its bcrypt hash is stored.
	sudo su postgres -c "psql -d $db_name -c 'CREATE EXTENSION IF NOT EXISTS pgcrypto'" > /dev/null
	sudo su postgres -c "psql -d $db_name -c \"UPDATE users SET \\\"passwordHash\\\" = crypt('$admin_password', gen_salt('bf', 8)) WHERE email = '$admin_email'\"" > /dev/null
	sudo su postgres -c "psql -d $db_name -c 'GRANT SELECT, INSERT, UPDATE, DELETE ON ALL TABLES IN SCHEMA public TO $db_user'" > /dev/null
	sudo su postgres -c "psql -d $db_name -c 'GRANT USAGE, SELECT ON ALL SEQUENCES IN SCHEMA public TO $db_user'" > /dev/null
	
	mkdir -p credentials
	chmod 700 credentials
	( umask 077 && echo "$db_user	$db_password" > "$credentials_file" )
	( umask 077 && echo "$admin_email	$admin_password" > "$admin_credentials_file" )
	echo -e "Generated new credentials in $credentials_file"
	echo -e "Temporary administrator login is in $admin_credentials_file (change the password after the first login)\n"
fi

#############################
# Node dependencies
#############################
if confirm "Install node dependencies"; then
	install_locked_dependencies bcrypt
	for plugin in plugins/*; do
		if [[ -f "$plugin/package-lock.json" ]]; then
			if [[ "$plugin" == "plugins/mcp-plugin-super-serial" ]]; then
				( cd "$plugin" && install_locked_dependencies serialport epoll )
			else
				( cd "$plugin" && install_locked_dependencies )
			fi
		fi
	done
	( cd plugins/mcp-plugin-alarm-decoder/node_modules/ad2usb && install_locked_dependencies )
fi

#############################
# HTTPS cert and key
#############################
if confirm "Generate new SSL cert and key"; then
	mkdir -p credentials
	subj="/CN=mcp.makeict.org/O=MakeICT/C=US/ST=Kansas/L=Wichita/OU=IT"

	openssl req -x509 -newkey rsa:2048 -keyout credentials/key.pem -out credentials/cert.pem -days 365 -nodes -subj "$subj"
fi

#############################
# Enable service
#############################
if confirm "Install and enable service"; then
	f=master-control-program.service
	sudo systemctl disable 'master-control-program' > /dev/null 2>&1
	echo "
		[Unit]
		Description=Master Control Program
		
		[Service]
		ExecStart=$(which node) $(pwd)/server-app.js
		WorkingDirectory=$(pwd)
		Restart=always

		[Install]
		WantedBy=multi-user.target
	" | awk '{$1=$1};1' > "$f"

	sudo systemctl enable "$(pwd)/$f"
	echo ""
	echo "    To start the service, use"
	echo "        sudo systemctl start $f"
	echo "    or reboot"
	echo "    To run manually, use"
	echo "        sudo node ./server-app.js"
fi
echo "Done!"
