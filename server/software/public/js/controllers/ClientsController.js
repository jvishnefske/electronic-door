app.factory('clientService', function($http, ajaxChecker) {
    var clientService = {
		'clients': [],
		'loaded': false,
		'onLoadListeners': [],
		'addOnLoadListener': function(callback){
			clientService.onLoadListeners.push(callback);
		},
		'reload': function(){
			$http.get('/api/clients').success(function(response){
				if(ajaxChecker.checkAjax(response)){
					response.forEach(clientService.merge);
					clientService.onLoadListeners.forEach(function(listener){
						listener();
					});
					clientService.loaded = true;
				}
			});
		},
		// Updates the matching known client in place (views hold references to it), or adds a new one.
		'merge': function(client){
			client.oldID = client.clientID;
			var known = clientService.clients.find(function(candidate){
				return candidate.clientID == client.clientID;
			});
			if(known){
				angular.extend(known, client);
			}else{
				clientService.clients.push(client);
			}
		},
	};
	
	clientService.reload();
	
	return clientService;
});

app.controller('clientsCtrl', function($scope, $http, authenticationService, ajaxChecker, clientService, pluginService, tunePlayer){
	$scope.clients = clientService.clients;
	$scope.clientPlugins = pluginService.clientPlugins;
	
	$scope.updateClient = function(client){
		var oldID = client.oldID;
		$http.put('/api/clients/' + oldID, client).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				client.oldID = client.clientID;
				// @TODO: give feedback
			}
		});
	};
	
	$scope.removeClient = function(client){
		$http.delete('/api/clients/' + client.clientID).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				var index = $scope.clients.indexOf(client);
				$scope.clients.splice(index, 1);
			}
		});
	};
	
	$scope.createClientPluginAssociation = function(client){
		$http.post('/api/clients/' + client.clientID + '/plugins/' + client.newPlugin).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				clientService.reload();
			}
		});
		client.newPlugin = null;
	};
	
	$scope.disassociatePlugin = function(client, plugin){
		$http.delete('/api/clients/' + client.clientID + '/plugins/' + plugin.name).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				clientService.reload();
			}
		});
	};
	
	$scope.doClientPluginAction = function(client, plugin, action){
		var params = {};
		for(var i=0; i<action.parameters.length; i++){
			var param = action.parameters[i];
			params[param.name] = param.value;
		}
		$http.post('/api/clients/' + client.clientID + '/plugins/' + plugin.name + '/actions/' + action.name, params).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				// @TODO: give feedback
			}
		});
	};
	
	$scope.saveClientPluginOption = function(client, plugin, option){
		var params = {'option': option.name, 'value': option.value};
		
		$http.put('/api/clients/' + client.clientID + '/plugins/' + plugin.name, params).success(function(response){
			if(ajaxChecker.checkAjax(response)){
				// @TODO: give feedback
			}
		});
	};
	
	$scope.playTune = function(tune){
		tunePlayer.play(tune);
	};
});
